// Which point and spot lights get shadow maps, how large and where, and which maps have to be drawn again.
#include "LampShadows.hpp"
#include "FrameRecorder.hpp"
#include "ViewMath.hpp"

#include <haniya/base/Parallel.hpp>
#include <haniya/render/Projection.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <utility>

namespace haniya::renderer::detail {
LampShadows::~LampShadows() {
    if (atlas) device->destroy(atlas);
}

void LampShadows::forget() {
    for (auto& [key, lamp] : lamps) lamp.drawn = {};
    blank = true;
}

void LampShadows::mark(const Lamp& lamp, bool on) {
    const auto row = size / cell, cells = lamp.size / cell;
    for (std::uint32_t m = 0; m < lamp.maps; ++m)
        for (std::uint32_t y = 0; y < cells; ++y)
            for (std::uint32_t x = 0; x < cells; ++x) taken[(lamp.at[m][1] + y) * row + lamp.at[m][0] + x] = on;
}

void LampShadows::release(Lamp& lamp) {
    mark(lamp, false);
    lamp.maps = 0;
}

bool LampShadows::place(Lamp& lamp, std::uint32_t pixels, std::uint32_t maps) {
    const auto row = size / cell, cells = pixels / cell;
    const auto free = [&](std::uint32_t x0, std::uint32_t y0) {
        for (std::uint32_t y = 0; y < cells; ++y)
            for (std::uint32_t x = 0; x < cells; ++x)
                if (taken[(y0 + y) * row + x0 + x]) return false;
        return true;
    };
    lamp.size = pixels, lamp.maps = 0, lamp.drawn = {};
    std::vector<std::array<std::uint32_t, 2>> spots;
    for (std::uint32_t y = 0; y < row && spots.size() < maps; y += cells)
        for (std::uint32_t x = 0; x < row && spots.size() < maps; x += cells)
            if (free(x, y)) spots.push_back({x, y});
    if (spots.size() < maps) return false;
    std::ranges::copy(spots, lamp.at.begin());
    lamp.maps = maps;
    mark(lamp, true);
    return true;
}

namespace {
constexpr std::uint32_t margin = 4;  // Pixels around the quarter turn that a map of a point light shows, for filters.

std::uint64_t mix(std::uint64_t h, std::uint64_t v) { return (h ^ v) * 0x9E3779B97F4A7C15ull ^ (h >> 29); }
std::uint64_t mix(std::uint64_t h, float v) { return mix(h, std::uint64_t{std::bit_cast<std::uint32_t>(v)}); }

struct Wanted {
    std::uint32_t light = 0;
    LampShadows::Key key;
    float pixels = 0;  // Across the picture that its light covers.
    std::uint32_t maps = 1, size = 0;
};

render::ViewItem viewOf(const render::LightItem& l, std::uint32_t map, std::uint32_t size) {
    using render::Vec3;
    const bool point = l.light.kind == render::LightKind::Point;
    static const std::array<Vec3, 6> faces{Vec3{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const auto forward = point ? faces[map] : normalized(l.direction);
    const Vec3 hint = std::abs(forward.y) < .99f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    const auto cross = [](Vec3 a, Vec3 b) { return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    const auto right = normalized(cross(forward, hint));
    render::ViewItem view;
    view.world.axis[0] = right, view.world.axis[1] = cross(right, forward), view.world.axis[2] = forward * -1.f;
    view.world.origin = l.position;
    const float inside = float(size - 2 * margin) / float(size);
    view.lens.fovY = 2 * std::atan((point ? 1.f : std::tan(std::min(l.light.outer, 1.5f))) / inside);
    // What surrounds the flame, such as the glass of the lamp, belongs to the lamp.
    view.lens.farPlane = l.light.range;
    view.lens.nearPlane = std::min(std::max(.05f, l.light.radius), l.light.range * .5f);
    return view;
}

bool boxInside(const float planes[6][4], const render::Bounds& b) {
    for (int p = 0; p < 6; ++p) {
        const auto* n = planes[p];
        if (n[0] * (n[0] >= 0 ? b.high.x : b.low.x) + n[1] * (n[1] >= 0 ? b.high.y : b.low.y) + n[2] * (n[2] >= 0 ? b.high.z : b.low.z) + n[3] < 0) return false;
    }
    return true;
}
}  // namespace

// The lamps whose light may be seen, with the size their maps deserve, largest first.
static std::vector<Wanted> wantedLamps(const render::Frame& frame, const std::deque<Renderer::Impl::Work>& works, std::size_t count) {
    std::vector<Wanted> wanted;
    for (std::uint32_t i = 0; i < frame.lights.size(); ++i) {
        const auto& l = frame.lights[i];
        if (!castsShadows(l.light) || l.light.kind == render::LightKind::Directional || !(l.light.range > 0)) continue;
        Wanted w{i, {l.entity.world, std::uint64_t{l.entity.generation} << 32 | l.entity.slot}, 0, l.light.kind == render::LightKind::Point ? 6u : 1u, 0};
        for (std::size_t v = 0; v < count; ++v) {
            const auto& work = works[v];
            if (work.canvas || work.shadow) continue;
            float planes[6][4];
            planesOf(work.rows, planes);
            const bool seen = std::ranges::all_of(planes, [&](const auto& p) {
                return p[0] * l.position.x + p[1] * l.position.y + p[2] * l.position.z + p[3] >= -l.light.range * std::hypot(p[0], p[1], p[2]);
            });
            if (!seen) continue;
            const float unit = std::hypot(work.rows[1][0], work.rows[1][1], work.rows[1][2]) * float(work.rect.height);
            const auto d = l.position - work.eye;
            const float away = render::isParallel(work.view->lens) ? 1.f : std::max(std::hypot(d.x, d.y, d.z), l.light.range * .5f);
            w.pixels = std::max(w.pixels, unit * l.light.range / away);
        }
        if (w.pixels > 0) wanted.push_back(w);
    }
    std::ranges::stable_sort(wanted, [](const Wanted& a, const Wanted& b) { return a.pixels > b.pixels; });
    return wanted;
}

Status FrameRecorder::planLamps() {
    if (ids || !options.shadows || !options.lampShadowSize || !options.shadowAtlas) return {};
    auto wanted = wantedLamps(frame, works, workCount);
    if (wanted.empty()) return {};
    const auto side = std::bit_floor(std::min(options.shadowAtlas, device->adapter().maxTextureSize));
    const auto largest = std::min(std::bit_floor(options.lampShadowSize), side);
    if (largest < LampShadows::cell)
        return Error{ErrorCode::OutOfRange, "renderer.shadows", "the shadow maps of lamps and their atlas have at least " + std::to_string(LampShadows::cell) + " pixels"};
    if (!impl.lampShadows) impl.lampShadows = std::make_unique<LampShadows>(*device);
    auto& s = *impl.lampShadows;
    if (s.pending) {
        const auto state = s.pending->load(std::memory_order_acquire);
        if (state == gpu::SubmissionState::Submitted) s.pending.reset();
        else if (state == gpu::SubmissionState::Abandoned || s.pending != list.submissionState()) s.pending.reset(), s.forget();
    }
    if (s.size != side) {
        if (s.atlas) device->destroy(std::exchange(s.atlas, {}));
        s.lamps.clear();
        s.size = 0;
        HANIYA_TRY(created, device->createTexture({side, side, gpu::Format::D32Float, gpu::DepthTarget | gpu::Sampled, "lamp shadows"}));
        s.atlas = created;
        s.size = side;
        s.blank = true;
        s.slot = std::get<std::uint32_t>(device->bindless(created));
        s.taken.assign(std::size_t(side / LampShadows::cell) * (side / LampShadows::cell), false);
    }
    ++s.frame;

    // The size that the picture shows, and smaller ones for all when they do not fit.
    for (auto& w : wanted) {
        const float across = w.maps == 6 ? w.pixels * .5f : w.pixels;
        const auto old = s.lamps.find(w.key);
        const auto fit = std::clamp(std::bit_ceil(std::uint32_t(std::min(across, float(largest)))), LampShadows::cell, largest);
        const bool keep = old != s.lamps.end() && old->second.maps == w.maps && old->second.size <= largest && across > float(old->second.size) * .4f && across < float(old->second.size) * 1.1f;
        w.size = keep ? old->second.size : fit;
    }
    const auto area = [&](std::uint32_t most) {
        std::uint64_t sum = 0;
        for (const auto& w : wanted) sum += std::uint64_t{std::min(w.size, most)} * std::min(w.size, most) * w.maps;
        return sum;
    };
    auto most = largest;
    while (most > LampShadows::cell && area(most) > std::uint64_t{side} * side) most /= 2;
    for (std::size_t room = std::uint64_t{side} * side, i = 0; i < wanted.size(); ++i) {
        wanted[i].size = std::min(wanted[i].size, most);
        const auto needs = std::size_t(wanted[i].size) * wanted[i].size * wanted[i].maps;
        if (needs > room) {
            stats.limits.push_back(std::to_string(wanted.size() - i) + " lamps have no room for their shadows in an atlas of " + std::to_string(side) + " pixels");
            wanted.resize(i);
            break;
        }
        room -= needs;
    }
    for (const auto& w : wanted) s.lamps[w.key].used = s.frame;
    std::erase_if(s.lamps, [&](auto& entry) {
        if (entry.second.used == s.frame) return false;
        s.release(entry.second);
        return true;
    });
    bool fits = true;
    for (const auto& w : wanted)
        if (auto& lamp = s.lamps[w.key]; lamp.maps && (lamp.size != w.size || lamp.maps != w.maps)) s.release(lamp);
    for (const auto& w : wanted)
        if (auto& lamp = s.lamps[w.key]; !lamp.maps) fits = fits && s.place(lamp, w.size, w.maps);
    if (!fits) {
        // In pieces: from the largest to the smallest they always fit.
        s.taken.assign(s.taken.size(), false);
        auto order = wanted;
        std::ranges::stable_sort(order, [](const Wanted& a, const Wanted& b) { return a.size > b.size; });
        for (const auto& w : order) s.place(s.lamps[w.key], w.size, w.maps);
    }
    return drawLamps(wanted.size(), [&](std::size_t i) { return std::pair{wanted[i].light, &s.lamps[wanted[i].key]}; });
}

// What a caster looks like in a shadow map, as a number that changes with it.
std::uint64_t FrameRecorder::lookOf(std::uint32_t i) const {
    const auto& item = frame.items[i];
    const auto& material = frame.materials[item.materialIndex].second;
    // Its shader moves it with the time or whatever it reads, or its bones do.
    const bool restless = !impl.shaderOf(frame, item, Kind::Shadow).empty() || (item.pose && frame.poses[item.pose - 1]);
    auto h = mix(mix(std::uint64_t{itemSlots[i]}, impl.slotTurns[itemSlots[i]]), item.meshVersion);
    h = mix(mix(h, frame.materialVersions.empty() ? std::uint64_t{1} : frame.materialVersions[item.materialIndex]), std::uint64_t{item.first} << 32 | item.count);
    if (material.effectiveAlphaMode() == 1)
        for (const auto version : frame.textureVersions) h = mix(h, version);
    return restless ? mix(h, impl.lampShadows->frame) : h;
}

Status FrameRecorder::drawLamps(std::size_t count, const std::function<std::pair<std::uint32_t, LampShadows::Lamp*>(std::size_t)>& at) {
    auto& s = *impl.lampShadows;
    struct Map {
        render::ViewItem view;
        float rows[4][4], planes[6][4];
        std::vector<std::uint32_t> casters;
        std::uint64_t shows = 0;
    };
    std::vector<std::uint32_t> casters;
    for (std::uint32_t i = 0; i < frame.blendedBegin; ++i)
        if (frame.items[i].castShadows) casters.push_back(i);
    std::vector<std::vector<Map>> all(count);
    base::parallel(count, [&](std::size_t i) {
        const auto [index, lamp] = at(i);
        const auto& l = frame.lights[index];
        all[i].resize(lamp->maps);
        for (std::uint32_t m = 0; m < lamp->maps; ++m) {
            auto& map = all[i][m];
            map.view = viewOf(l, m, lamp->size);
            viewRows(map.view, 1, map.rows);
            planesOf(map.rows, map.planes);
            map.shows = mix(mix(std::uint64_t{1}, options.levelOfDetail), std::uint64_t{lamp->size});
            for (const auto& row : map.rows)
                for (const float v : row) map.shows = mix(map.shows, v);
        }
        const auto p = l.position;
        for (const auto c : casters) {
            const auto& item = frame.items[c];
            const auto& b = item.bounds;
            if (!(item.layers & l.light.layers)) continue;
            const float x = std::clamp(p.x, b.low.x, b.high.x) - p.x, y = std::clamp(p.y, b.low.y, b.high.y) - p.y, z = std::clamp(p.z, b.low.z, b.high.z) - p.z;
            if (x * x + y * y + z * z > l.light.range * l.light.range) continue;
            const auto look = lookOf(c);
            for (auto& map : all[i])
                if (boxInside(map.planes, b)) map.casters.push_back(c), map.shows = mix(map.shows, look);
        }
    });

    lampAtlas = s.atlas;
    Work* w = nullptr;
    for (std::size_t i = 0; i < count; ++i) {
        const auto [index, lamp] = at(i);
        const auto& light = frame.lights[index].light;
        shadowsOf[index] = std::uint32_t(shadows.size()) + 1;
        for (std::uint32_t m = 0; m < lamp->maps; ++m) {
            auto& map = all[i][m];
            ShadowGpu data{};
            std::memcpy(data.rows, map.rows, sizeof data.rows);
            const auto& lens = map.view.lens;
            const float info[4] = {2 * std::tan(lens.fovY * .5f) / float(lamp->size), lens.nearPlane, options.shadowNormalBias, lens.farPlane};
            const float place[4] = {float(lamp->at[m][0] * LampShadows::cell), float(lamp->at[m][1] * LampShadows::cell), float(lamp->size), light.radius};
            std::ranges::copy(info, data.info), std::ranges::copy(place, data.place);
            shadows.push_back(data);
            if (lamp->drawn[m] == map.shows) continue;
            lamp->drawn[m] = map.shows;
            if (!w) w = &acquire(false, true, 0, false);
            auto& face = w->faces.emplace_back();
            face.rect = {std::int32_t(place[0]), std::int32_t(place[1]), lamp->size, lamp->size};
            std::memcpy(face.rows, map.rows, sizeof face.rows);
            face.eye = map.view.world.origin;
            // Shapes are as exact as half a pixel of the map can show.
            face.detail = {face.eye.x, face.eye.y, face.eye.z, options.levelOfDetail > 0 ? 2 / info[0] : 0.f};
            face.begin = std::uint32_t(w->batches.size());
            emitCasters(*w, map.casters, std::uint32_t(workCount + w->faces.size() - 1));
            face.end = std::uint32_t(w->batches.size());
            ++stats.lampMaps;
        }
    }
    if (w) s.pending = list.submissionState();
    return {};
}

Status FrameRecorder::drawLampMaps(gpu::CommandList& l) {
    auto& s = *impl.lampShadows;
    l.beginPass({{}, gpu::DepthAttachment{s.atlas, s.blank ? std::optional(1.f) : std::nullopt}});
    if (!std::exchange(s.blank, false))
        for (const auto& face : works[workCount - 1].faces) l.clearRect(std::nullopt, 1.f, face.rect.x, face.rect.y, face.rect.width, face.rect.height);
    const auto left = stats.leftOut;
    auto drawn = drawWorks(l, Which::Lamps, {desc.format, false, 1, gpu::Format::D32Float}, {}, noTexture);
    l.endPass();
    if (stats.leftOut != left) s.forget();  // Their pipelines will be there soon.
    return drawn;
}
}  // namespace haniya::renderer::detail
