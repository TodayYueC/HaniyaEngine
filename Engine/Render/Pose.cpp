#include <haniya/render/Components.hpp>
#include <haniya/render/Pose.hpp>
#include <algorithm>
#include <cmath>

namespace haniya::render {
namespace {
using base::Affine;
Vec3 least(Vec3 a, Vec3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
Vec3 most(Vec3 a, Vec3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }

// Around a box after a transform.
Bounds placed(const Bounds& box, const Affine& m) {
    const auto middle = m.point((box.low + box.high) * .5f), half = (box.high - box.low) * .5f;
    const auto reach = [&](auto of) { return std::abs(of(m.axis[0])) * half.x + std::abs(of(m.axis[1])) * half.y + std::abs(of(m.axis[2])) * half.z; };
    const Vec3 size{reach([](Vec3 v) { return v.x; }), reach([](Vec3 v) { return v.y; }), reach([](Vec3 v) { return v.z; })};
    return {middle - size, middle + size};
}
}  // namespace

Posed poseOf(const world::World& world, world::EntityHandle entity, const MeshData& mesh) {
    if (!mesh.bends()) return {};
    for (std::optional<world::EntityHandle> at = entity; at; at = world.parent(*at))
        if (const auto* pose = world.find<Pose>(*at)) return {*at, pose->data};
    return {};
}

Status validate(const PoseData& pose) {
    for (std::size_t i = 0; i < pose.joints.size(); ++i)
        if (!pose.joints[i].finite()) return Error{ErrorCode::InvalidValue, "core.Pose.joints[" + std::to_string(i) + "]", "must be finite"};
    for (std::size_t i = 0; i < pose.morphs.size(); ++i)
        if (!std::isfinite(pose.morphs[i])) return Error{ErrorCode::InvalidValue, "core.Pose.morphs[" + std::to_string(i) + "]", "must be finite"};
    return {};
}

Status fits(const PoseData& pose, const MeshData& mesh) {
    std::size_t joints = 0, morphs = 0;
    if (!pose.joints.empty())
        for (const auto& b : mesh.skin.binds) joints = std::max<std::size_t>(joints, std::size_t(b.joint) + 1);
    if (!pose.morphs.empty())
        for (const auto& m : mesh.morphs) morphs = std::max<std::size_t>(morphs, std::size_t(m.channel) + 1);
    if (joints > pose.joints.size())
        return Error{ErrorCode::InvalidValue, "core.Pose.joints", "the pose has " + std::to_string(pose.joints.size()) + " joints, but the mesh needs " + std::to_string(joints)};
    if (morphs > pose.morphs.size())
        return Error{ErrorCode::InvalidValue, "core.Pose.morphs", "the pose has " + std::to_string(pose.morphs.size()) + " shapes, but the mesh needs " + std::to_string(morphs)};
    return {};
}

std::shared_ptr<const PoseData> blend(const std::shared_ptr<const PoseData>& a, const std::shared_ptr<const PoseData>& b, float alpha) {
    if (!a || !b || a == b || alpha >= 1 || a->joints.size() != b->joints.size() || a->morphs.size() != b->morphs.size()) return b;
    // Between two steps joints turn so little that straight lines are as good as arcs.
    auto out = std::make_shared<PoseData>(*a);
    const auto mix = [alpha](Vec3& from, Vec3 to) { from = from + (to - from) * alpha; };
    for (std::size_t i = 0; i < out->joints.size(); ++i) {
        auto& j = out->joints[i];
        const auto& to = b->joints[i];
        mix(j.axis[0], to.axis[0]), mix(j.axis[1], to.axis[1]), mix(j.axis[2], to.axis[2]), mix(j.origin, to.origin);
    }
    for (std::size_t i = 0; i < out->morphs.size(); ++i) out->morphs[i] += (b->morphs[i] - out->morphs[i]) * alpha;
    return out;
}

std::vector<Vec3> bent(const MeshData& mesh, const PoseData& pose) {
    std::vector<Vec3> out(vertexCount(mesh));
    for (std::uint32_t v = 0; v < out.size(); ++v) out[v] = vertexPosition(mesh, v);
    if (!pose.morphs.empty())
        for (const auto& m : mesh.morphs)
            if (const float amount = pose.morphs[m.channel]; amount != 0)
                for (std::size_t i = 0; i < m.positions.size(); ++i) out[m.first + i] = out[m.first + i] + m.positions[i] * amount;
    if (pose.joints.empty() || mesh.skin.empty()) return out;
    std::vector<Affine> moves;
    for (const auto& b : mesh.skin.binds) moves.push_back(pose.joints[b.joint] * b.inverse);
    const auto n = mesh.skin.perVertex;
    for (std::size_t v = 0; v < out.size(); ++v) {
        Vec3 sum{};
        for (std::size_t i = v * n; i < (v + 1) * n; ++i)
            if (mesh.skin.weights[i] > 0) sum = sum + moves[mesh.skin.joints[i]].point(out[v]) * mesh.skin.weights[i];
        out[v] = sum;
    }
    return out;
}

Bounds bentBounds(const MeshData& mesh, const MeshMeasures& measures, std::size_t part, const PoseData& pose, Vec3 margin) {
    if (!pose.morphs.empty())
        for (std::size_t i = 0; i < mesh.morphs.size(); ++i) margin = margin + measures.morphs[i] * std::abs(pose.morphs[mesh.morphs[i].channel]);
    const auto& box = measures.parts[part];
    if (pose.joints.empty() || mesh.skin.empty()) return {box.low - margin, box.high + margin};
    std::optional<Bounds> all;
    for (const auto& [bind, own] : measures.binds[part]) {
        const auto& b = mesh.skin.binds[bind];
        const auto now = placed({own.low - margin, own.high + margin}, pose.joints[b.joint] * b.inverse);
        all = all ? Bounds{least(all->low, now.low), most(all->high, now.high)} : now;
    }
    return *all;
}
}  // namespace haniya::render
