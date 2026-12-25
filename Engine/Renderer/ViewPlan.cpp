// What each view draws: records (instance slots) in draw order, grouped into batches that share a
// mesh range, material and handedness. Layers and pick filtering happen here; the frustum test
// happens on the GPU.
#include "CustomPasses.hpp"
#include "FrameRecorder.hpp"
#include "ViewMath.hpp"

#include <haniya/render/Half.hpp>
#include <haniya/render/Projection.hpp>
#include <haniya/render/ViewOrder.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <utility>

namespace haniya::renderer::detail {
using render::DrawItem;
using render::Frame;

namespace {
// Only fold the canonical label quads. Hand-authored distance fields with arbitrary
// topology, vertex colours or normals continue through the ordinary mesh path.
bool glyphRun(const Frame& frame, const DrawItem& item) {
    if (!item.canvas || !frame.materials[item.materialIndex].second.distanceField) return false;
    const auto& m = *item.data;
    if (!m.layout.empty() || m.topology != render::Topology::Triangles) return false;
    if (item.first || !item.count || item.count != m.indices.size() || item.count % 6 ||
        m.positions.size() != item.count / 6 * 4 || m.uvs.size() != m.positions.size() ||
        m.normals.size() != m.positions.size() || !m.colors.empty() || !m.uvs1.empty()) return false;
    for (std::uint32_t i = 0; i < item.count; i += 6) {
        const auto v = i / 6 * 4;
        const std::array indices{v, v + 1, v + 2, v, v + 2, v + 3};
        if (!std::equal(indices.begin(), indices.end(), m.indices.begin() + i)) return false;
        const auto a = m.positions[v], b = m.positions[v + 2];
        const auto u = m.uvs[v], t = m.uvs[v + 2];
        if (a.z != 0 || b.z != 0 || m.positions[v + 1] != render::Vec3{b.x, a.y, 0} ||
            m.positions[v + 3] != render::Vec3{a.x, b.y, 0} ||
            m.uvs[v + 1] != render::Vec2{t.x, u.y} || m.uvs[v + 3] != render::Vec2{u.x, t.y}) return false;
        for (auto j = v; j < v + 4; ++j)
            if (m.normals[j] != render::Vec3{0, 0, 1}) return false;
    }
    return true;
}
}  // namespace

void FrameRecorder::retire(Work& w) {
    if (!w.buffers) return;
    auto& b = *w.buffers;
    for (auto* old : {&b.records, &b.batches, &b.scratch, &b.visible, &b.args, &b.glyphs})
        if (*old) list.release(std::exchange(*old, {}));
}

FrameRecorder::Work& FrameRecorder::acquire(bool canvas, bool shadow, std::uint32_t layers, bool allowReuse, bool offscreen,
                                           std::size_t offscreenIdx) {
    if (works.size() == workCount) works.emplace_back();
    auto& w = works[workCount++];
    // Shaders decide what may share a batch, so any recompilation starts over.
    const bool reuse = allowReuse && w.layout && w.layout == frame.batchLayout && w.slots == impl.slotLayout &&
                       w.shaders == materials->generation && w.placed == impl.placed && w.canvas == canvas && w.shadow == shadow &&
                       w.offscreen == offscreen && w.offscreenIndex == offscreenIdx && w.layers == layers &&
                       w.leveled == (options.levelOfDetail > 0);
    if (!reuse) {
        ++stats.rebuiltPlans;
        retire(w);
        w = Work{};
        // A plan sorted for its own camera must not pass for one in frame order later.
        w.layout = allowReuse ? frame.batchLayout : 0;
        w.slots = impl.slotLayout;
        w.shaders = materials->generation;
        w.placed = impl.placed;
        w.layers = layers;
        w.canvas = canvas;
        w.shadow = shadow;
        w.offscreen = offscreen;
        w.offscreenIndex = offscreenIdx;
        w.leveled = options.levelOfDetail > 0;
    }
    return w;
}

void FrameRecorder::closeBatch(Work& w, std::uint32_t source, std::uint32_t first, Kind kind, bool glyphs, bool leveled) {
    const auto& item = frame.items[source];
    const auto* mesh = meshes[item.meshIndex];
    const auto start = static_cast<std::uint32_t>(mesh->indices.offset / (mesh->wideIndices ? 4 : 2));
    const auto count = static_cast<std::uint32_t>(w.records.size() / 4) - first;
    constexpr std::uint32_t infinite = 0x7c00;  // As half a float.
    struct Range {
        std::uint32_t count, first;
        std::uint32_t error = 0, next = infinite;
        std::uint32_t cluster = render::MeshLevel::whole;
    };
    std::vector<Range> ranges;
    const auto clusters = leveled && std::ranges::any_of(item.data->clusters, [&](const auto& c) { return c.part == item.part; });
    if (!clusters) ranges.push_back({glyphs ? 6u : item.count, item.first});
    if (leveled)
        for (const auto& level : item.data->levels) {
            const std::uint32_t error = render::toHalf(level.error);
            if (level.part != item.part || error == infinite) continue;
            const Range next{level.count, static_cast<std::uint32_t>(item.data->indices.size()) + level.first, error, infinite, level.cluster};
            const bool follows = !ranges.empty() && ranges.back().cluster == next.cluster;
            if (follows && error == ranges.back().error) {
                ranges.back() = next;  // As good, with fewer triangles.
                continue;
            }
            if (follows) ranges.back().next = error;
            ranges.push_back(next);
        }
    const auto words = std::size_t(count) * 4;
    const std::vector<std::uint32_t> records(w.records.end() - std::ptrdiff_t(words), w.records.end());
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const auto& range = ranges[i];
        const auto begin = first + static_cast<std::uint32_t>(i) * count;
        w.batches.push_back({begin, begin + count, range.count, start + range.first});
        w.draws.push_back(i ? 0 : static_cast<std::uint32_t>(ranges.size()));
        w.itemOf.push_back(source);
        w.kinds.push_back(kind);
        if (ranges.size() == 1) return;
        w.levels = true;
        if (i) w.records.insert(w.records.end(), records.begin(), records.end());
        for (std::uint32_t r = begin; r < begin + count; ++r) w.records[r * 4 + 3] = range.error | range.next << 16;
        if (range.cluster == render::MeshLevel::whole) continue;
        w.clusters.resize(std::size_t(begin) * 2, noTexture);
        for (std::uint32_t r = 0; r < count; ++r)
            w.clusters.insert(w.clusters.end(), {mesh->bufferSlot, mesh->clusterBase + range.cluster * std::uint32_t(sizeof(ClusterGpu))});
    }
}

void FrameRecorder::emitView(Work& w, const render::ViewItem& view, bool canvas, bool jitter) {
    const std::uint32_t from = canvas ? frame.canvasBegin : 0;
    const std::uint32_t to = canvas ? static_cast<std::uint32_t>(frame.items.size()) : frame.canvasBegin;
    w.view = &view;
    w.aspect = static_cast<float>(w.rect.width) / static_cast<float>(w.rect.height);
    viewRows(view, w.aspect, w.rows);
    const float unit = std::hypot(w.rows[1][0], w.rows[1][1], w.rows[1][2]) * static_cast<float>(w.rect.height) * .5f;  // pixels
    const float errors = w.leveled ? unit / options.levelOfDetail : 0;
    w.detail = {view.world.origin.x, view.world.origin.y, view.world.origin.z, render::isParallel(view.lens) ? -errors : errors};
    w.jitter = {};
    if (temporal && jitter) {
        w.jitter = {2 * jitterPixels[0] / static_cast<float>(w.rect.width), 2 * jitterPixels[1] / static_cast<float>(w.rect.height)};
        for (int i = 0; i < 2; ++i)
            for (int c = 0; c < 4; ++c) w.rows[i][c] += w.jitter[i] * w.rows[3][c];
    }
    w.eye = view.world.origin;
    if (!w.batches.empty()) return;
    w.records.reserve(std::size_t(to - from) * 4);
    auto visible = [&](const DrawItem& item) { return (item.layers & view.lens.layers) && (!ids || item.pick); };
    auto emit = [&](std::uint32_t i, std::uint32_t end, Kind kind, auto indexOf) {
        while (i < end) {
            const auto source = indexOf(i++);
            const auto& item = frame.items[source];
            if (!visible(item)) continue;
            const auto first = static_cast<std::uint32_t>(w.records.size() / 4);
            const bool glyphs = glyphRun(frame, item);
            const auto levels = [&](std::uint32_t k) { return w.leveled && k < frame.blendedBegin && impl.takesLevels(frame, frame.items[k]); };
            const bool leveled = levels(source);
            auto append = [&](std::uint32_t k) {
                const auto& current = frame.items[k];
                if (!glyphs) {
                    w.records.insert(w.records.end(), {itemSlots[k], current.pick, current.materialIndex, 0});
                    return;
                }
                const auto& m = *current.data;
                for (std::size_t v = 0; v < m.positions.size(); v += 4) {
                    const auto a = m.positions[v], b = m.positions[v + 2];
                    const auto u = m.uvs[v], t = m.uvs[v + 2];
                    w.glyphs.push_back({{a.x, a.y, b.x, b.y}, {u.x, u.y, t.x, t.y}});
                    w.records.insert(w.records.end(), {itemSlots[k], current.pick, current.materialIndex,
                                                      std::uint32_t(w.glyphs.size())});
                }
            };
            append(source);
            while (i < end) {
                const auto next = indexOf(i);
                const auto& candidate = frame.items[next];
                if (!visible(candidate)) break;
                if (glyphs) {
                    if (item.material != candidate.material || !glyphRun(frame, candidate) ||
                        item.hasScissor != candidate.hasScissor || (item.hasScissor && item.scissor != candidate.scissor) ||
                        (item.world.determinant() < 0) != (candidate.world.determinant() < 0)) break;
                } else if (!impl.batchable(frame, item, candidate, ids) || leveled != levels(next) || glyphRun(frame, candidate)) break;
                append(next);
                ++i;
            }
            closeBatch(w, source, first, kind, glyphs, leveled);
        }
    };
    const auto direct = [](std::uint32_t i) { return i; };
    if (canvas) {
        emit(from, to, ids ? Kind::IdsCanvas : Kind::Canvas, direct);
    } else {
        emit(from, frame.blendedBegin, ids ? Kind::Ids : Kind::Opaque, direct);
        const auto kind = ids ? Kind::Ids : Kind::Blended;
        if (render::needsBlendOrder(frame, view)) {
            const auto order = render::blendOrderForView(frame, view);
            emit(0, static_cast<std::uint32_t>(order.size()), kind, [&](auto i) { return order[i].index; });
        } else {
            emit(frame.blendedBegin, to, kind, direct);
        }
    }
}

Status FrameRecorder::planViews() {
    std::vector<bool> claimedView(frame.views.size(), false);
    if (useM2C)
        for (const auto& p : options.pipeline.passes)
            if (p.kind == PassKind::Graphics && p.renderScene && p.viewIndex) {
                if (*p.viewIndex >= frame.views.size())
                    return Error{ErrorCode::OutOfRange, "pipeline.pass." + p.name + ".viewIndex", "viewIndex exceeds frame views"};
                claimedView[*p.viewIndex] = true;
            }
    // A camera that sees nothing but canvas items, in front of a camera that shows the scene, belongs to the
    // user interface: with a scene of its own it would cover that picture with sky. It still does while the interface is
    // hidden and it sees nothing at all, but the camera behind it does.
    struct Scene {
        Rect rect;
        bool filled;
    };
    std::vector<Scene> scenes;
    const auto sees = [&](const render::ViewItem& view, std::size_t from, std::size_t to) {
        return std::any_of(frame.items.begin() + std::ptrdiff_t(from), frame.items.begin() + std::ptrdiff_t(to),
                           [&](const auto& item) { return (item.layers & view.lens.layers) != 0; });
    };
    const auto isOverlay = [&](const render::ViewItem& view, const Rect& rect) {
        if (scenes.empty() || sees(view, 0, frame.canvasBegin)) return false;
        const bool drawn = sees(view, frame.canvasBegin, frame.items.size());
        return std::any_of(scenes.begin(), scenes.end(), [&](const Scene& s) {
            const auto& r = s.rect;
            return (drawn || s.filled) && r.x <= rect.x && r.y <= rect.y && r.x + r.width >= rect.x + rect.width && r.y + r.height >= rect.y + rect.height;
        });
    };
    auto plan = [&](bool canvas) {
        for (std::size_t vi = 0; vi < frame.views.size(); ++vi) {
            if (!canvas && claimedView[vi]) continue;
            const auto& view = frame.views[vi];
            const auto rect = canvas ? pixels(view.lens, desc.width, desc.height) : pixels(view.lens, width, height);
            if (rect.width == 0 || rect.height == 0) continue;
            if (!canvas) {
                if (isOverlay(view, rect)) continue;
                scenes.push_back({rect, sees(view, 0, frame.canvasBegin)});
            }
            auto& w = acquire(canvas, false, view.lens.layers, canvas || !render::needsBlendOrder(frame, view));
            w.rect = rect;
            emitView(w, view, canvas, !canvas);
        }
    };
    if (options.threeD && (frame.canvasBegin || !activeSky.empty() || hasDefaultSky || !options.pipeline.empty()))
        plan(false);
    if (useM2C) {
        offscreenViews.reserve(options.pipeline.passes.size());
        for (std::size_t pi = 0; pi < options.pipeline.passes.size(); ++pi) {
            const auto& p = options.pipeline.passes[pi];
            if (p.kind != PassKind::Graphics || !p.renderScene) continue;
            HANIYA_TRY(ext, offscreenPassExtent(impl, frame, options, p, width, height));
            const render::ViewItem* vptr = nullptr;
            if (p.camera) {
                if (auto e = render::validate(p.camera->lens)) return *e;
                offscreenViews.push_back({{}, p.camera->world, p.camera->lens});
                vptr = &offscreenViews.back();
            } else if (p.viewIndex) {
                vptr = &frame.views[*p.viewIndex];
            } else if (!frame.views.empty()) {
                vptr = &frame.views[0];
            } else {
                return Error{ErrorCode::MissingInput, "pipeline.pass." + p.name, "renderScene pass requires a camera or frame view"};
            }
            auto& w = acquire(false, false, vptr->lens.layers, !render::needsBlendOrder(frame, *vptr), true, pi);
            w.rect = {0, 0, ext.first, ext.second};
            // What is laid over the picture of the scene has to meet its pixels.
            const auto shown = pixels(vptr->lens, width, height);
            const bool beside = !p.shader.empty() || p.depthName() == "sceneDepth" || targetsSceneColor(p);
            emitView(w, *vptr, false, beside && !p.camera && ext == std::pair{width, height} && shown.width == width && shown.height == height);
        }
    }
    if (options.canvas && frame.canvasBegin < frame.items.size())
        plan(true);
    return {};
}

void FrameRecorder::emitCasters(Work& w) {
    const auto casts = [&, layers = frame.lights[shadowLight].light.layers](const render::DrawItem& item) { return item.castShadows && (item.layers & layers); };
    for (std::uint32_t i = 0; i < frame.blendedBegin;) {
        const auto& item = frame.items[i];
        if (!casts(item)) {
            ++i;
            continue;
        }
        std::uint32_t j = i + 1;
        const auto& matI = frame.materials[item.materialIndex].second;
        const auto& shI = impl.shaderOf(frame, item, Kind::Shadow);
        const bool mirI = item.world.determinant() < 0;
        const bool leveled = w.leveled && impl.takesLevels(frame, item);
        while (j < frame.blendedBegin && casts(frame.items[j]) && frame.items[j].geometry == item.geometry && frame.items[j].first == item.first &&
               frame.items[j].count == item.count &&
               impl.shaderOf(frame, frame.items[j], Kind::Shadow) == shI && leveled == (w.leveled && impl.takesLevels(frame, frame.items[j])) &&
               frame.materials[frame.items[j].materialIndex].second.polygonOffset == matI.polygonOffset &&
               frame.materials[frame.items[j].materialIndex].second.pointSize == matI.pointSize &&
               frame.materials[frame.items[j].materialIndex].second.lineWidth == matI.lineWidth &&
               frame.materials[frame.items[j].materialIndex].second.cull == matI.cull &&
               (!matI.cull || *matI.cull == render::CullMode::None || (frame.items[j].world.determinant() < 0) == mirI))
            ++j;
        const auto first = static_cast<std::uint32_t>(w.records.size() / 4);
        for (std::uint32_t k = i; k < j; ++k)
            w.records.insert(w.records.end(), {itemSlots[k], frame.items[k].pick, frame.items[k].materialIndex, 0});
        closeBatch(w, i, first, Kind::Shadow, false, leveled);
        i = j;
    }
}

// Cascaded shadows for the first directional light that casts them, fitted to the first 3D view:
// cascades side by side in one depth atlas, drawn from the opaque casters.
Status FrameRecorder::planCascades() {
    for (std::size_t i = 0; i < workCount && !mainView; ++i)
        if (!works[i].canvas && !works[i].offscreen)
            mainView = &works[i];
    if (!ids && options.shadows && mainView && options.shadowSize > 0 && options.shadowCascades > 0)
        for (std::size_t i = 0; i < frame.lights.size(); ++i)
            if (frame.lights[i].light.kind == render::LightKind::Directional && frame.lights[i].light.castShadows) {
                shadowLight = static_cast<std::uint32_t>(i);
                break;
            }
    if (shadowLight == UINT32_MAX) return {};
    if (const auto limit = device->adapter().maxTextureSize; std::uint64_t{options.shadowCascades} * options.shadowSize > limit)
        return Error{ErrorCode::OutOfRange, "renderer.shadows",
                     std::to_string(options.shadowCascades) + " shadow cascades of " + std::to_string(options.shadowSize) +
                         " pixels do not fit side by side in the " + std::to_string(limit) + " pixels a texture of " + device->adapter().name + " holds"};
    const auto& view = *mainView->view;
    const float aspect = mainView->aspect;
    std::optional<render::Bounds> casters;
    for (std::uint32_t i = 0; i < frame.blendedBegin; ++i)
        if (frame.items[i].castShadows && (frame.items[i].layers & frame.lights[shadowLight].light.layers)) {
            const auto& b = frame.items[i].bounds;
            if (!casters)
                casters = b;
            casters->low = {std::min(casters->low.x, b.low.x), std::min(casters->low.y, b.low.y), std::min(casters->low.z, b.low.z)};
            casters->high = {std::max(casters->high.x, b.high.x), std::max(casters->high.y, b.high.y), std::max(casters->high.z, b.high.z)};
        }
    const float near = view.lens.nearPlane, far = std::max(near * 1.01f, std::min(view.lens.farPlane, options.shadowDistance));
    float split = near;
    cascades.resize(options.shadowCascades);
    for (std::uint32_t c = 0; c < options.shadowCascades; ++c) {
        const float t = static_cast<float>(c + 1) / static_cast<float>(options.shadowCascades);
        // Practical split: mostly logarithmic, partly uniform.
        const float splitEnd = .75f * near * std::pow(far / near, t) + .25f * (near + (far - near) * t);
        cascades[c] = fitCascade(view, aspect, split, splitEnd, frame.lights[shadowLight].direction, casters ? &*casters : nullptr,
                                 options.shadowSize);
        cascades[c].info[2] = options.shadowNormalBias;
        cascades[c].info[3] = options.shadowBias;
        split = splitEnd;
        auto& w = acquire(false, true, 0, true);
        w.rect = {static_cast<std::int32_t>(c * options.shadowSize), 0, options.shadowSize, options.shadowSize};
        std::memcpy(w.rows, cascades[c].rows, sizeof w.rows);
        w.detail = mainView->detail;  // The shadow of what is seen, or surfaces would shade themselves.
        if (w.batches.empty()) emitCasters(w);
    }
    return {};
}

}  // namespace haniya::renderer::detail
