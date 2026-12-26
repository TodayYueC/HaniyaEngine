// What casts shadows: batches of casters, and the cascades of directional lights.
#include "FrameRecorder.hpp"
#include "ViewMath.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>

namespace haniya::renderer::detail {
bool castsShadows(const render::Light& light) {
    return light.castShadows && light.intensity * std::max({light.color.x, light.color.y, light.color.z}) > 0;
}

// The items, in the order of the frame, for the view with this number. Large meshes of one kind are drawn together.
void FrameRecorder::emitCasters(Work& w, std::span<const std::uint32_t> items, std::uint32_t view) {
    for (std::size_t i = 0; i < items.size();) {
        const auto& item = frame.items[items[i]];
        std::size_t j = i + 1;
        const auto& matI = frame.materials[item.materialIndex].second;
        const auto& shI = impl.shaderOf(frame, item, Kind::Shadow);
        const bool mirI = item.world.determinant() < 0;
        const bool leveled = w.leveled && impl.takesLevels(frame, item);
        const auto alike = [&](const render::DrawItem& other) {
            const auto& mat = frame.materials[other.materialIndex].second;
            return other.geometry == item.geometry && other.first == item.first && other.count == item.count && impl.shaderOf(frame, other, Kind::Shadow) == shI &&
                   leveled == (w.leveled && impl.takesLevels(frame, other)) && mat.polygonOffset == matI.polygonOffset && mat.pointSize == matI.pointSize &&
                   mat.lineWidth == matI.lineWidth && mat.cull == matI.cull &&
                   (!matI.cull || *matI.cull == render::CullMode::None || (other.world.determinant() < 0) == mirI);
        };
        while (j < items.size() && alike(frame.items[items[j]])) ++j;
        const auto first = static_cast<std::uint32_t>(w.records.size() / 4);
        for (std::size_t k = i; k < j; ++k)
            w.records.insert(w.records.end(), {itemSlots[items[k]], view, frame.items[items[k]].materialIndex, 0});
        closeBatch(w, items[i], first, Kind::Shadow, false, leveled);
        i = j;
    }
}

// Cascaded shadows for the directional lights that cast them, fitted to the first 3D view: a row of cascades for each in
// one depth texture, drawn from the opaque casters.
Status FrameRecorder::planCascades() {
    for (std::size_t i = 0; i < workCount && !mainView; ++i)
        if (!works[i].canvas && !works[i].offscreen)
            mainView = &works[i];
    if (ids || !options.shadows || !mainView || !options.shadowSize || !options.shadowCascades) return {};
    std::vector<std::uint32_t> suns;
    for (std::uint32_t i = 0; i < frame.lights.size(); ++i)
        if (frame.lights[i].light.kind == render::LightKind::Directional && castsShadows(frame.lights[i].light)) suns.push_back(i);
    if (suns.empty()) return {};
    cascadeWidth = options.shadowCascades * options.shadowSize, cascadeHeight = std::uint32_t(suns.size()) * options.shadowSize;
    if (const auto limit = device->adapter().maxTextureSize; std::uint64_t{options.shadowCascades} * options.shadowSize > limit || suns.size() * std::uint64_t{options.shadowSize} > limit)
        return Error{ErrorCode::OutOfRange, "renderer.shadows",
                     std::to_string(options.shadowCascades) + " shadow cascades of " + std::to_string(options.shadowSize) +
                         " pixels for " + std::to_string(suns.size()) + " light(s) do not fit side by side in the " + std::to_string(limit) + " pixels a texture of " + device->adapter().name + " holds"};
    const auto& view = *mainView->view;
    const float aspect = mainView->aspect;
    const float near = view.lens.nearPlane, far = std::max(near * 1.01f, std::min(view.lens.farPlane, options.shadowDistance));
    for (std::uint32_t row = 0; row < suns.size(); ++row) {
        const auto& sun = frame.lights[suns[row]];
        const auto layers = sun.light.layers;
        const auto casts = [&](const render::DrawItem& item) { return item.castShadows && (item.layers & layers); };
        std::optional<render::Bounds> casters;
        for (std::uint32_t i = 0; i < frame.blendedBegin; ++i)
            if (casts(frame.items[i])) {
                const auto& b = frame.items[i].bounds;
                if (!casters) casters = b;
                casters->low = {std::min(casters->low.x, b.low.x), std::min(casters->low.y, b.low.y), std::min(casters->low.z, b.low.z)};
                casters->high = {std::max(casters->high.x, b.high.x), std::max(casters->high.y, b.high.y), std::max(casters->high.z, b.high.z)};
            }
        shadowsOf[suns[row]] = std::uint32_t(shadows.size()) + 1;
        float split = near;
        for (std::uint32_t c = 0; c < options.shadowCascades; ++c) {
            const float t = static_cast<float>(c + 1) / static_cast<float>(options.shadowCascades);
            // Practical split: mostly logarithmic, partly uniform.
            const float splitEnd = .75f * near * std::pow(far / near, t) + .25f * (near + (far - near) * t);
            auto cascade = fitCascade(view, aspect, split, splitEnd, sun.direction, casters ? &*casters : nullptr, options.shadowSize);
            cascade.info[2] = options.shadowNormalBias;
            cascade.info[3] = options.shadowBias;
            const float place[4] = {float(c * options.shadowSize), float(row * options.shadowSize), float(options.shadowSize), std::tan(std::clamp(sun.light.radius, 0.f, 1.5f))};
            std::ranges::copy(place, cascade.place);
            shadows.push_back(cascade);
            split = splitEnd;
            auto& w = acquire(false, true, layers, true);
            w.rect = {static_cast<std::int32_t>(c * options.shadowSize), static_cast<std::int32_t>(row * options.shadowSize), options.shadowSize, options.shadowSize};
            std::memcpy(w.rows, cascade.rows, sizeof w.rows);
            w.detail = mainView->detail;  // The shadow of what is seen, or surfaces would shade themselves.
            if (!w.batches.empty()) continue;
            std::vector<std::uint32_t> items;
            for (std::uint32_t i = 0; i < frame.blendedBegin; ++i)
                if (casts(frame.items[i])) items.push_back(i);
            emitCasters(w, items, 0);
        }
    }
    return {};
}

}  // namespace haniya::renderer::detail
