#include "FrameRecorder.hpp"
#include "Bend.hpp"
#include "Smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace haniya::renderer::detail {
namespace {
std::uint32_t strideOf(const render::MeshData& mesh) {
    const auto any = [&](auto list) { return std::ranges::any_of(mesh.morphs, [&](const auto& m) { return !(m.*list).empty(); }); };
    return any(&render::MeshMorph::tangents) ? 9u : any(&render::MeshMorph::normals) ? 6u : 3u;
}

// The joints of a vertex, heaviest first, as 16 bits each for the joint and its share; the shares add up to 65535.
void packWeights(const render::MeshSkin& skin, std::vector<std::uint32_t>& out) {
    const std::size_t n = skin.perVertex;
    out.resize(skin.joints.size());
    std::vector<std::size_t> order(n);
    for (std::size_t v = 0; v < skin.joints.size() / n; ++v) {
        const auto* joints = &skin.joints[v * n];
        const auto* weights = &skin.weights[v * n];
        std::iota(order.begin(), order.end(), std::size_t(0));
        std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return weights[a] > weights[b]; });
        std::uint32_t left = 65535;
        for (std::size_t i = 0; i < n; ++i) {
            const auto share = std::min(left, std::uint32_t(std::lround(weights[order[i]] * 65535.f)));
            out[v * n + i] = joints[order[i]] | share << 16;
            left -= share;
        }
        out[v * n] += left << 16;
    }
}
}  // namespace

Status makeBend(gpu::Device& d, GpuDevice::Impl::Fresh& fresh, const render::MeshData& mesh, bool aside) {
    std::vector<std::uint32_t> data;
    if (!mesh.skin.empty()) packWeights(mesh.skin, data);
    auto& o = fresh.object;
    const auto stride = strideOf(mesh);
    std::uint64_t floats = data.size();
    for (const auto& m : mesh.morphs) o.morphAt.push_back(std::uint32_t(floats * 4)), floats += m.positions.size() * stride;
    if (floats * 4 > 0xffffffffull) return Error{ErrorCode::OutOfRange, "device.mesh", "the shapes of a mesh are limited to 4 GiB"};
    data.resize(std::size_t(floats));
    for (std::size_t i = 0; i < mesh.morphs.size(); ++i) {
        const auto& m = mesh.morphs[i];
        for (std::size_t v = 0; v < m.positions.size(); ++v) {
            const render::Vec3 all[]{m.positions[v], m.normals.empty() ? render::Vec3{} : m.normals[v], m.tangents.empty() ? render::Vec3{} : m.tangents[v]};
            std::memcpy(&data[o.morphAt[i] / 4 + v * stride], all, stride * sizeof(float));
        }
    }
    const auto bytes = std::as_bytes(std::span(data));
    const gpu::BufferDesc desc{std::max<std::uint64_t>(bytes.size(), 4), gpu::Storage | gpu::TransferDestination, gpu::Memory::Device, "weights and shapes"};
    HANIYA_TRY(buffer, aside ? d.createBuffer(desc) : d.createBuffer(desc, bytes));
    o.bend = buffer;
    if (aside && !bytes.empty())
        if (auto e = d.fill(buffer, bytes)) return e;
    HANIYA_TRY(slot, d.bindless(buffer));
    o.bendSlot = slot;
    fresh.bytes += bytes.size();
    return {};
}

void writeBend(std::span<std::byte> data, std::uint64_t at, std::uint32_t past, const render::MeshData& mesh, const GpuDevice::Impl::Object& o, const render::PoseData& pose) {
    const auto joints = at + sizeof(BendGpu), morphs = joints + mesh.skin.binds.size() * 48;
    const bool skinned = !mesh.skin.empty() && !pose.joints.empty();
    std::uint32_t used = 0;
    for (std::size_t i = 0; i < mesh.morphs.size() && !pose.morphs.empty(); ++i) {
        const float amount = pose.morphs[mesh.morphs[i].channel];
        if (amount == 0 || mesh.morphs[i].positions.empty()) continue;
        const MorphGpu m{o.morphAt[i], mesh.morphs[i].first, std::uint32_t(mesh.morphs[i].positions.size()), amount};
        std::memcpy(&data[morphs + used++ * sizeof m], &m, sizeof m);
    }
    const BendGpu head{o.bendSlot, skinned ? mesh.skin.perVertex : 0, std::uint32_t(joints), std::uint32_t(morphs), used, strideOf(mesh), past, 0};
    std::memcpy(&data[at], &head, sizeof head);
    if (!skinned) return;
    for (std::size_t i = 0; i < mesh.skin.binds.size(); ++i) {
        const auto& b = mesh.skin.binds[i];
        const auto m = pose.joints[b.joint] * b.inverse;
        const float rows[3][4]{{m.axis[0].x, m.axis[1].x, m.axis[2].x, m.origin.x}, {m.axis[0].y, m.axis[1].y, m.axis[2].y, m.origin.y}, {m.axis[0].z, m.axis[1].z, m.axis[2].z, m.origin.z}};
        std::memcpy(&data[joints + i * sizeof rows], rows, sizeof rows);
    }
}

// Where each of the frame's poses goes. Entries at rest keep their place, so that the others stay where they are when one begins to move.
void FrameRecorder::placePoses() {
    std::uint64_t at = 0;
    impl.poseAt.clear();
    for (const auto& p : frame.poses) {
        impl.poseAt.push_back(p ? std::uint32_t(at / 16) + 1 : 0);
        at += bendBytes(*frame.meshSources[p.meshIndex].data);
    }
    poseBytes = at;
}

Status FrameRecorder::uploadPoses() {
    if (temporal) {
        auto& before = impl.smoothing->poses;
        std::vector<SmoothingState::Posed> now(frame.poses.size());
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::size_t> places;  // only needed when the order changed
        pastPoses.assign(now.size(), nullptr);
        for (std::size_t i = 0; i < now.size(); ++i) {
            const auto& p = frame.poses[i];
            now[i] = {p.shown, frame.meshes[p.meshIndex].first, p.data};
            const auto matches = [&](const auto& old) { return old.entity == now[i].entity && old.mesh == now[i].mesh; };
            const SmoothingState::Posed* old = i < before.size() && matches(before[i]) ? &before[i] : nullptr;
            if (!old && !before.empty()) {
                if (places.empty())
                    for (std::size_t k = 0; k < before.size(); ++k) places[{before[k].entity.slot, before[k].entity.generation}] = k;
                if (const auto it = places.find({p.shown.slot, p.shown.generation}); it != places.end() && matches(before[it->second])) old = &before[it->second];
            }
            if (old && p.data && old->data && old->data != p.data) pastPoses[i] = old->data;
        }
        before = std::move(now);
    }
    if (std::ranges::none_of(impl.poseAt, [](auto at) { return at != 0; })) return {};
    const bool moved = std::ranges::any_of(pastPoses, [](const auto& p) { return p != nullptr; });
    std::vector<std::byte> data(poseBytes * (moved ? 2 : 1));
    if (data.size() > 0xffffffffull) return Error{ErrorCode::OutOfRange, "renderer.poses", "the poses of one picture are limited to 4 GiB"};
    for (std::size_t i = 0; i < frame.poses.size(); ++i) {
        const auto& p = frame.poses[i];
        if (!p) continue;
        const auto& mesh = *frame.meshSources[p.meshIndex].data;
        const auto at = std::uint64_t(impl.poseAt[i] - 1) * 16;
        const bool past = moved && pastPoses[i] && !render::fits(*pastPoses[i], mesh);
        writeBend(data, at, past ? std::uint32_t(poseBytes + at) : 0, mesh, *meshes[p.meshIndex], *p.data);
        if (past) writeBend(data, poseBytes + at, 0, mesh, *meshes[p.meshIndex], *pastPoses[i]);
    }
    HANIYA_TRY(b, transient(data, data.size(), gpu::Storage, "poses"));
    header.env.poses = slotOf(b);
    return {};
}
}  // namespace haniya::renderer::detail
