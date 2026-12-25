// Where things were in the previous frame: transforms by slot, views, time and the uniforms of
// vertex hooks. Only temporal accumulation needs any of it.
#include "FrameRecorder.hpp"
#include "Smoothing.hpp"
#include "ViewMath.hpp"

#include <haniya/render/Projection.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace haniya::renderer::detail {
namespace {
bool same(const PastInstance& a, const PastInstance& b) { return std::memcmp(&a, &b, sizeof a) == 0; }

std::uint64_t keyOf(render::MaterialHandle h) { return std::uint64_t(h.generation) << 32 | h.slot; }

// rows(past) * inverse(rows(now)), so that a pixel and its depth name a point of the previous frame.
void reproject(const float now[4][4], const float past[4][4], float out[4][4]) {
    render::Matrix4 rows;
    std::memcpy(rows.data(), now, sizeof rows);
    const auto back = render::inverse(rows);
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            double sum = 0;
            for (int k = 0; k < 4; ++k) sum += past[r][k] * back[k * 4 + c];
            out[r][c] = static_cast<float>(sum);
        }
}
}  // namespace

// Before the views are planned: history images, and this draw's place in the jitter pattern.
Status FrameRecorder::beginTemporal() {
    if (!impl.smoothing) impl.smoothing = std::make_unique<SmoothingState>(*device, impl.pipes);
    auto& s = *impl.smoothing;
    if (auto e = s.resize(width, height)) return e;
    // Drawing the same frame again accumulates; what it says about jumps counts once.
    repeated = s.snapshot && s.snapshot == frame.snapshot;
    if ((frame.cut && !repeated) || options.antialias.restart) s.forget();
    jitterPixels = SmoothingState::jitter(s.draws);
    return {};
}

// Previous transforms of every slot. A slot is written when it moved, and once more when it stops.
Status FrameRecorder::uploadPast() {
    auto& s = *impl.smoothing;
    const auto count = impl.slotCount;
    const bool restart = s.views.empty() || s.drawn.empty();
    const auto currentOf = [&](std::uint32_t slot) {
        PastInstance p;
        std::memcpy(p.rows, impl.onGpu[slot].rows, sizeof p.rows);
        std::memcpy(p.params, impl.onGpu[slot].params, sizeof p.params);
        return p;
    };
    s.drawn.resize(count);
    s.moving.assign(count, false);
    if (!s.past || count > s.capacity) {
        const auto capacity = std::max({64u, count, s.capacity * 2});
        HANIYA_TRY(grown, device->createBuffer({std::uint64_t{capacity} * sizeof(PastInstance), gpu::Storage | gpu::TransferDestination,
                                               gpu::Memory::Device, "previous instances"}));
        if (s.past) list.release(s.past);
        s.past = grown;
        s.pastSlot = slotOf(s.past);
        s.capacity = capacity;
        s.stored.clear();
    }
    list.use(s.past);
    std::vector<std::uint32_t> touched;
    std::vector<bool> fresh(count, false);
    if (restart || s.stored.size() < count) {
        touched.resize(count);
        for (std::uint32_t i = 0; i < count; ++i) touched[i] = i;
    } else {
        touched = s.recent;
        if (!repeated)
            for (auto i : frame.jumps) s.fresh.push_back(itemSlots[i]);
        touched.insert(touched.end(), s.changed.begin(), s.changed.end());
        touched.insert(touched.end(), s.fresh.begin(), s.fresh.end());
        std::sort(touched.begin(), touched.end());
        touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
    }
    if (!restart)
        for (auto slot : s.fresh) fresh[slot] = true;
    s.changed.clear();
    s.fresh.clear();
    const bool complete = s.stored.size() >= count;
    s.stored.resize(count);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> runs;
    for (auto slot : touched) {
        const auto now = currentOf(slot);
        const PastInstance past = restart ? now : fresh[slot] ? PastInstance{} : s.drawn[slot];
        s.moving[slot] = !same(past, now);
        s.drawn[slot] = now;
        if (complete && same(past, s.stored[slot])) continue;
        s.stored[slot] = past;
        if (!runs.empty() && slot - runs.back().second <= 8) runs.back().second = slot + 1;
        else runs.push_back({slot, slot + 1});
    }
    s.recent.clear();
    for (auto slot : touched)
        if (s.moving[slot]) s.recent.push_back(slot);
    if (runs.empty()) return {};
    std::vector<PastInstance> staged;
    for (auto [first, last] : runs) staged.insert(staged.end(), s.stored.begin() + first, s.stored.begin() + last);
    HANIYA_TRY(staging, device->createBuffer({bytesOf(staged).size(), gpu::TransferSource, gpu::Memory::Upload, "previous changes"}, bytesOf(staged)));
    std::uint64_t offset = 0;
    for (auto [first, last] : runs) {
        const auto bytes = std::uint64_t{last - first} * sizeof(PastInstance);
        list.copyBuffer(staging, offset, s.past, std::uint64_t{first} * sizeof(PastInstance), bytes);
        offset += bytes;
    }
    list.release(staging);
    list.barrier();
    return {};
}

// Where the vertices of meshes were that have been written anew since the previous frame.
Status FrameRecorder::uploadPastMeshes() {
    auto& before = impl.smoothing->meshes;
    std::vector<SmoothingState::Mesh> now(frame.meshes.size());
    pastMeshes.assign(frame.meshes.size(), noTexture);
    std::map<std::uint64_t, std::size_t> places;  // only needed when the order changed
    for (std::size_t i = 0; i < now.size(); ++i) {
        const auto& source = frame.meshSources[i];
        const auto handle = frame.meshes[i].first;
        now[i] = {std::uint64_t(handle.generation) << 32 | handle.slot, source.version, source.data};
        const SmoothingState::Mesh* old = i < before.size() && before[i].key == now[i].key ? &before[i] : nullptr;
        if (!old && !before.empty()) {
            if (places.empty())
                for (std::size_t k = 0; k < before.size(); ++k) places[before[k].key] = k;
            if (const auto it = places.find(now[i].key); it != places.end()) old = &before[it->second];
        }
        const auto count = render::vertexCount(*source.data);
        if (!old || old->version == source.version || render::vertexCount(*old->data) != count) continue;
        std::vector<render::Vec3> positions(count);
        for (std::uint32_t v = 0; v < count; ++v) positions[v] = render::vertexPosition(*old->data, v);
        HANIYA_TRY(b, transient(bytesOf(positions), bytesOf(positions).size(), gpu::Storage, "previous vertices"));
        pastMeshes[i] = slotOf(b);
    }
    before = std::move(now);
    return {};
}

// Views, times and uniforms of both frames; then this frame becomes the previous one.
Status FrameRecorder::uploadMotion() {
    auto& s = *impl.smoothing;
    if (auto e = uploadPast()) return e;
    if (std::ranges::any_of(pastPoses, [](const auto& p) { return p != nullptr; }))
        for (std::size_t i = 0; i < frame.items.size(); ++i)
            if (const auto pose = frame.items[i].pose; pose && pastPoses[pose - 1]) s.moving[itemSlots[i]] = true;

    // Materials keep their place in the packed uniforms; only the uniform values go back in time.
    // Textures and buffers stay current, since a replaced one may be gone.
    auto past = packed.extraBytes;
    std::map<std::uint64_t, std::pair<std::uint64_t, std::vector<std::byte>>> uniforms;
    for (std::size_t i = 0; i < frame.materials.size(); ++i) {
        const auto& [handle, material] = frame.materials[i];
        const auto it = material.shader.empty() ? materials->entries.end() : materials->entries.find(material.shader);
        if (it == materials->entries.end() || it->second.uniforms.empty()) continue;
        if (it->second.mode == ShaderMode::Raw ? !it->second.shader.find("motionVertexMain") : !hasHook(it->second.hooks, ShaderHook::Vertex)) continue;
        const auto at = packed.materials[i].extraOffset;
        const auto begin = packed.extraBytes.begin() + at, end = begin + it->second.texturesOffset;
        if (const auto old = s.uniforms.find(keyOf(handle)); old != s.uniforms.end() && old->second.first == it->second.generation)
            std::copy(old->second.second.begin(), old->second.second.end(), past.begin() + at);
        uniforms.emplace(keyOf(handle), std::pair{it->second.generation, std::vector<std::byte>(begin, end)});
    }
    std::uint32_t pastExtra = 0;
    if (!past.empty()) {
        HANIYA_TRY(b, transient(past, past.size(), gpu::Storage, "previous material uniforms"));
        pastExtra = slotOf(b);
    }

    if (auto e = uploadPastMeshes()) return e;

    std::vector<SmoothingState::View> views;
    std::vector<MotionViewGpu> data;
    for (std::size_t i = 0; i < workCount; ++i) {
        auto& w = works[i];
        if (w.canvas || w.shadow || w.offscreen) continue;
        SmoothingState::View now{w.view->camera, w.rect, {}, w.eye};
        viewRows(*w.view, w.aspect, now.rows);
        const auto old = std::find_if(s.views.begin(), s.views.end(), [&](const auto& v) {
            return v.camera == now.camera && v.rect.x == now.rect.x && v.rect.y == now.rect.y && v.rect.width == now.rect.width &&
                   v.rect.height == now.rect.height;
        });
        const bool known = old != s.views.end();
        const auto& before = known ? *old : now;
        const auto& lens = w.view->lens;
        MotionViewGpu m{};
        std::memcpy(m.now, now.rows, sizeof m.now);
        std::memcpy(m.past, before.rows, sizeof m.past);
        m.eye[0] = before.eye.x; m.eye[1] = before.eye.y; m.eye[2] = before.eye.z;
        m.time = known ? s.time : options.time;
        m.tick = known ? s.tick : header.pad[0];
        m.instances = s.pastSlot;
        m.extra = pastExtra;
        m.near = lens.nearPlane;
        m.far = lens.farPlane;
        m.orthographic = render::isParallel(lens);
        w.motionIndex = static_cast<std::uint32_t>(data.size());
        data.push_back(m);

        TemporalView view{w.rect, {}};
        reproject(now.rows, before.rows, view.push.past);
        view.push.flags = (known ? 0u : 1u) | (render::isParallel(lens) ? 2u : 0u);
        view.push.near = lens.nearPlane;
        view.push.far = lens.farPlane;
        const float rect[4] = {static_cast<float>(w.rect.x), static_cast<float>(w.rect.y), static_cast<float>(w.rect.width),
                               static_cast<float>(w.rect.height)};
        std::copy(rect, rect + 4, view.push.rect);
        view.push.jitter[0] = w.jitter[0];
        view.push.jitter[1] = w.jitter[1];
        temporalViews.push_back(view);
        views.push_back(now);
    }
    if (!data.empty()) {
        HANIYA_TRY(b, transient(bytesOf(data), bytesOf(data).size(), gpu::Storage, "motion views"));
        motionSlot = slotOf(b);
    }
    motionAnything = std::any_of(works.begin(), works.end(), [&](const Work& w) {
        if (w.canvas || w.shadow || w.offscreen) return false;
        for (std::size_t b = 0; b < w.batches.size(); ++b)
            if (w.draws[b] && movesOnItsOwn(w, b)) return true;
        return false;
    });
    s.views = std::move(views);
    s.uniforms = std::move(uniforms);
    s.time = options.time;
    s.tick = header.pad[0];
    s.snapshot = frame.snapshot;
    s.turn = 1 - s.turn;
    ++s.draws;
    return {};
}

// Depth and the two cameras explain the motion of everything else. A blended surface leaves no
// depth, and a vertex hook may move what its transform does not.
bool FrameRecorder::movesOnItsOwn(const Work& w, std::size_t b) const {
    const auto& item = frame.items[w.itemOf[b]];
    const auto& material = frame.materials[item.materialIndex].second;
    if (!material.shader.empty())
        if (const auto it = materials->entries.find(material.shader); it != materials->entries.end()) {
            if (it->second.mode == ShaderMode::Raw) return it->second.shader.find("motionVertexMain") != nullptr;
            if (it->second.mode == ShaderMode::Hooks && hasHook(it->second.hooks, ShaderHook::Vertex)) return true;
        }
    if (impl.pipes.rehearsing || w.kinds[b] == Kind::Blended || pastMeshes[item.meshIndex] != noTexture) return true;
    const auto& moving = impl.smoothing->moving;
    for (std::uint32_t r = w.batches[b].first; r < w.batches[b].end; ++r)
        if (moving[w.records[4 * r]]) return true;
    return false;
}

}  // namespace haniya::renderer::detail
