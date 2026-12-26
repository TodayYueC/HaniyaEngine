// Draw calls of the planned views.
#include "Atmosphere.hpp"
#include "CustomPasses.hpp"
#include "FrameRecorder.hpp"
#include "ViewMath.hpp"

#include <haniya/render/Projection.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>
#include <tuple>

namespace haniya::renderer::detail {

namespace {
// A canvas item's normalised clip rectangle inside its view, in target pixels.
Rect scissorOf(const render::DrawItem& item, const Rect& view) {
    const float nx0 = std::clamp(item.scissor[0], 0.0f, 1.0f);
    const float ny0 = std::clamp(item.scissor[1], 0.0f, 1.0f);
    const float nx1 = std::clamp(item.scissor[0] + item.scissor[2], nx0, 1.0f);
    const float ny1 = std::clamp(item.scissor[1] + item.scissor[3], ny0, 1.0f);
    const long rx0 = view.x, ry0 = view.y;
    const long rx1 = rx0 + static_cast<long>(view.width), ry1 = ry0 + static_cast<long>(view.height);
    const long sx0 = std::clamp(rx0 + std::lround(nx0 * static_cast<float>(view.width)), rx0, rx1);
    const long sy0 = std::clamp(ry0 + std::lround(ny0 * static_cast<float>(view.height)), ry0, ry1);
    const long sx1 = std::clamp(rx0 + std::lround(nx1 * static_cast<float>(view.width)), sx0, rx1);
    const long sy1 = std::clamp(ry0 + std::lround(ny1 * static_cast<float>(view.height)), sy0, ry1);
    return {static_cast<std::int32_t>(sx0), static_cast<std::int32_t>(sy0),
            static_cast<std::uint32_t>(sx1 - sx0), static_cast<std::uint32_t>(sy1 - sy0)};
}
}  // namespace

std::array<float, 4> FrameRecorder::clearOf(bool linear) const {
    if (ids)
        return std::array<float, 4>{0, 0, 0, 0};
    const auto& c = options.clear;
    if (!linear)
        return std::array<float, 4>{c.r, c.g, c.b, c.a};
    // The inverse of what the target's last step applies: the hardware's sRGB curve, or gamma 2.2.
    const auto decode = [hardware = isSrgb(desc.format)](float v) {
        if (!hardware) return std::pow(v, 2.2f);
        return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
    };
    return std::array<float, 4>{decode(c.r), decode(c.g), decode(c.b), c.a};
}

Status FrameRecorder::drawSky(gpu::CommandList& l, const Work& w, const PassShape& pass) {
    if (!activeSky.empty()) {
        HANIYA_TRY(skyPipe, impl.skyPipeline(activeSky, pass.format, *pass.depth, pass.samples));
        l.setPipeline(skyPipe);
        const auto rays = skyRays(*w.view, w.aspect, w.jitter);
        SkyConstants sc{};
        sc.right[0] = rays.right.x; sc.right[1] = rays.right.y; sc.right[2] = rays.right.z;
        sc.up[0] = rays.up.x; sc.up[1] = rays.up.y; sc.up[2] = rays.up.z;
        sc.forward[0] = rays.forward.x; sc.forward[1] = rays.forward.y; sc.forward[2] = rays.forward.z;
        sc.eye[0] = w.eye.x; sc.eye[1] = w.eye.y; sc.eye[2] = w.eye.z;
        sc.lens[0] = rays.x; sc.lens[1] = rays.y;
        sc.frame = constants.frame;
        sc.encode = pass.encode;
        l.pushConstants(std::as_bytes(std::span(&sc, 1)));
        l.draw(3);
        ++stats.drawCalls;
        ++stats.inputTriangles;
    } else if (hasDefaultSky && skyParamsBuf) {
        if (!impl.atm) impl.atm = std::make_unique<AtmosphereState>(*device, impl.pipes);
        return impl.atm->drawDefaultSky(l, *materials, pass.format, *pass.depth, pass.samples, *w.view, w.aspect, w.jitter, slotOf(skyParamsBuf), pass.encode, stats);
    }
    return {};
}

// How many draws from the batch b on one indirect call can take: those of other meshes too, as long as nothing but the
// meshes and the uniforms of the materials differ.
std::uint32_t FrameRecorder::drawnTogether(const Work& w, std::size_t b, std::size_t end, const std::string& shader, Kind kind, bool motion) const {
    auto count = w.draws[b];
    const auto& item = frame.items[w.itemOf[b]];
    const auto* mesh = meshes[item.meshIndex];
    const auto glyphs = [&](std::size_t i) { return w.canvas && w.records[4 * w.batches[i].first + 3] != 0; };
    if (!options.mergeDraws || !device->adapter().multiDrawIndirect || !mesh->pagedBytes || mesh->topology != render::Topology::Triangles || glyphs(b) ||
        (!shader.empty() && materials->entries.at(shader).mode == ShaderMode::Raw) || (motion && pastMeshes[item.meshIndex] != noTexture)) return count;
    const bool mirrored = item.world.determinant() < 0;
    for (auto n = b + count; n < end && count + w.draws[n] <= device->adapter().maxDraws; n = b + count) {
        const auto& next = frame.items[w.itemOf[n]];
        const auto* other = meshes[next.meshIndex];
        if (w.kinds[n] != w.kinds[b] || other->indices.buffer.index != mesh->indices.buffer.index ||
            other->indices.buffer.generation != mesh->indices.buffer.generation || bool(other->bend) != bool(mesh->bend) || other->topology != mesh->topology || glyphs(n) ||
            (next.world.determinant() < 0) != mirrored || next.hasScissor != item.hasScissor || (item.hasScissor && next.scissor != item.scissor)) break;
        if (next.materialIndex != item.materialIndex && frame.materialGroups[next.materialIndex] != frame.materialGroups[item.materialIndex] &&
            (!render::samePipeline(frame.materials[item.materialIndex].second, frame.materials[next.materialIndex].second) ||
             impl.shaderOf(frame, item, kind) != impl.shaderOf(frame, next, kind))) break;
        if (motion && (pastMeshes[next.meshIndex] != noTexture || !movesOnItsOwn(w, n))) break;
        count += w.draws[n];
    }
    return count;
}

Status FrameRecorder::drawWorks(gpu::CommandList& l, Which which, const PassShape& pass, std::array<float, 4> clear,
                                std::uint32_t shadowMap, std::size_t offscreenIdx) {
    const auto limited = [&](const char* what, float wanted, float most) {
        if (wanted <= most) return;
        std::ostringstream note;
        note << what << ' ' << wanted << " is drawn as " << most << ", the most of " << device->adapter().name;
        if (std::ranges::find(stats.limits, note.str()) == stats.limits.end()) stats.limits.push_back(note.str());
    };
    const bool motion = which == Which::Motion;  // shadowMap is the motion data then
    gpu::PipelineHandle current{};
    bool clockwise = false;
    gpu::BufferHandle boundIndices{};
    bool boundWide = false;
    // Keep the descriptor index in range even if the driver prefetches it before
    // the shader's branch. Slot zero can also be a real atlas, so use a separate flag.
    constants.hasShadowMap = (!motion && shadowMap != noTexture ? 1u : 0u) | pass.inputs << 1;
    constants.shadowMap = shadowMap != noTexture ? shadowMap : 0;
    if (impl.pipes.rehearsing && which != Which::Canvas) {
        const auto kind = motion ? Kind::Motion : which == Which::Shadow || which == Which::Lamps ? Kind::Shadow : Kind::Opaque;
        const Renderer::Impl::Shape shape{kind, pass.format, pass.samples, pass.depth, pass.output ? std::optional(*pass.output) : std::nullopt, pass.queue, unlit && kind != Kind::Shadow, activeFog};
        if (std::ranges::find(impl.shapes, shape) == impl.shapes.end()) impl.shapes.push_back(shape);
    }
    const auto lit = std::pair{constants.frame, constants.clusters};
    for (const auto& w : works) {
        if (which == Which::Offscreen) {
            if (!w.offscreen || w.offscreenIndex != offscreenIdx) continue;
        } else {
            if (w.offscreen) continue;
            if ((which == Which::Shadow || which == Which::Lamps) != w.shadow || (which == Which::Lamps) != !w.faces.empty()) continue;
            if ((which == Which::ThreeD || motion) && w.canvas) continue;
            if (which == Which::Canvas && !w.canvas) continue;
        }
        constants.encode = (pass.encode ? 1u : 0u) | (w.canvas ? 2u : 0u);
        if (motion) constants.clusters = w.motionIndex;
        constants.frame = w.canvas ? canvasFrame : lit.first;
        Rect currentScissor;
        const auto enter = [&](const Rect& rect) {
            l.setViewport(static_cast<float>(rect.x), static_cast<float>(rect.y), static_cast<float>(rect.width), static_cast<float>(rect.height));
            l.setScissor(rect.x, rect.y, rect.width, rect.height);
            currentScissor = rect;
        };
        if (w.faces.empty()) enter(w.rect);
        const auto liesOnAnother = [&] {
            for (const auto& under : works) {
                if (&under == &w) return false;
                const auto &a = under.rect, &b = w.rect;
                if (!under.canvas && !under.shadow && !under.offscreen && a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height) return true;
            }
            return false;
        };
        if (!w.canvas && !w.shadow && !motion && (pass.background == Background::Draw || (pass.background == Background::Kept && liesOnAnother()))) {
            if (!w.offscreen) l.clearRect(clear, pass.keepDepth ? std::nullopt : std::optional(1.0f), w.rect.x, w.rect.y, w.rect.width, w.rect.height);
            if (!ids && w.view && pass.sky) {
                if (auto e = drawSky(l, w, pass)) return e;
                current = {};
                clockwise = false;
            }
        }
        constants.visible = w.visible;
        constants.viewRecord = w.viewIndex;
        const auto look = [&](const float (&rows)[4][4], render::Vec3 eye) {
            std::memcpy(constants.view, rows, sizeof rows);
            constants.eye[0] = eye.x, constants.eye[1] = eye.y, constants.eye[2] = eye.z;
            constants.eye[3] = !w.shadow && render::isParallel(w.view->lens) ? 1.0f : 0.0f;
        };
        look(w.rows, w.eye);
        const auto skipped = [&](std::size_t b) {
            using Queue = render::SceneQueue;
            return (w.kinds[b] == Kind::Opaque && (pass.queue == Queue::Transparent || pass.queue == Queue::None)) ||
                   (w.kinds[b] == Kind::Blended && (pass.queue == Queue::Opaque || pass.queue == Queue::None)) || (motion && !movesOnItsOwn(w, b));
        };
        auto face = w.faces.begin();
        for (std::size_t b = 0; b < w.batches.size();) {
            for (; face != w.faces.end() && face->begin <= b; ++face)
                if (face->end > b) look(face->rows, face->eye), enter(face->rect);
            const auto last = w.faces.empty() ? w.batches.size() : std::prev(face)->end;
            if (skipped(b)) {
                b += w.draws[b];
                continue;
            }
            const auto& item = frame.items[w.itemOf[b]];
            const Rect wantScissor = w.canvas && item.hasScissor ? scissorOf(item, w.rect) : w.faces.empty() ? w.rect : currentScissor;
            if (wantScissor.x != currentScissor.x || wantScissor.y != currentScissor.y ||
                wantScissor.width != currentScissor.width || wantScissor.height != currentScissor.height) {
                l.setScissor(wantScissor.x, wantScissor.y, wantScissor.width, wantScissor.height);
                currentScissor = wantScissor;
            }
            const auto& material = frame.materials[item.materialIndex].second;
            const auto* mesh = meshes[item.meshIndex];
            const auto kind = motion ? Kind::Motion : w.kinds[b];
            const auto* shader = &impl.shaderOf(frame, item, kind);
            if (pass.output && !shader->empty() && materials->entries.at(*shader).mode != ShaderMode::Hooks) {
                // Such a shader writes its colour itself and knows no surface to ask for.
                static const std::string standard;
                const auto left = "shader." + *shader + " in pass." + options.pipeline.passes[offscreenIdx].name;
                if (std::ranges::find(stats.fallbacks, left) == stats.fallbacks.end()) stats.fallbacks.push_back(left);
                shader = &standard;
            }
            HANIYA_TRY(handle, impl.pipeline(*shader, kind, material, pass.format, unlit && !w.shadow,
                                             mesh->topology, activeFog, pass.samples, pass.depth, pass.output, options.leaveUnready));
            // What can move waits for its motion as well: without it, the average of the frames before would shine through.
            const auto number = std::uint64_t(handle.generation) << 32 | handle.index;
            if (handle && options.leaveUnready && temporal && !motion && !w.shadow && !w.canvas && !impl.smoothing->withMotion.contains(number)) {
                HANIYA_TRY(moves, impl.pipeline(impl.shaderOf(frame, item, Kind::Motion), Kind::Motion, material, gpu::Format::RGBA16Float, unlit, mesh->topology, activeFog, 1, depth->format, nullptr, true));
                if (moves) impl.smoothing->withMotion.insert(number);
                else handle = {};
            }
            if (!handle) {
                ++stats.leftOut;
                const auto end = b + w.draws[b];
                // Once it is drawn, the history knows only what was behind it.
                if (temporal && !motion && !w.shadow)
                    for (; b < end; ++b)
                        for (auto k = w.batches[b].first; k < w.batches[b].end; ++k) impl.smoothing->fresh.push_back(w.records[4 * k]);
                b = end;
                continue;
            }
            if (handle.index != current.index || handle.generation != current.generation) {
                l.setPipeline(handle);
                current = handle;
                clockwise = false;
            }
            // A mirrored transform turns the winding over; the front face follows it.
            const bool mirrored = item.world.determinant() < 0;
            if (mirrored != clockwise) {
                l.setFrontFace(mirrored);
                clockwise = mirrored;
            }
            if (mesh->indices.buffer.index != boundIndices.index || mesh->indices.buffer.generation != boundIndices.generation || mesh->wideIndices != boundWide) {
                l.setIndexBuffer(mesh->indices.buffer, 0, mesh->wideIndices);
                boundIndices = mesh->indices.buffer;
                boundWide = mesh->wideIndices;
            }
            const bool glyphs = w.canvas && w.records[4 * w.batches[b].first + 3] != 0;
            if (motion) constants.hasShadowMap = pastMeshes[item.meshIndex] == noTexture ? 0u : (pastMeshes[item.meshIndex] + 1) << 1;
            const auto count = drawnTogether(w, b, last, *shader, kind, motion);
            const bool several = count > w.draws[b];
            constants.vertices = glyphs ? slotOf(w.buffers->glyphs) : several ? noTexture : mesh->bufferSlot;
            constants.vertexBase = glyphs ? 5u : mesh->vertexBase; // mesh offsets are 16-byte aligned
            const bool points = mesh->topology == render::Topology::Points;
            if (points) limited("pointSize", material.pointSize, device->adapter().maxPointSize);
            if (mesh->topology == render::Topology::Lines) {
                limited("lineWidth", material.lineWidth, device->adapter().maxLineWidth);
                l.setLineWidth(std::min(material.lineWidth, device->adapter().maxLineWidth));
            }
            // The same rule as the pipeline's: only a mask of a multisampled pass becomes coverage.
            const bool coverage = pass.samples > 1 && kind == Kind::Opaque && material.effectiveAlphaMode() == 1;
            constants.encode = (constants.encode & 3u) | (coverage ? 4u : 0u) | (mesh->bend ? 8u : 0u) |
                (points ? std::uint32_t(std::min(material.pointSize, device->adapter().maxPointSize) * 16) << 8 : 0u);
            l.pushConstants(std::as_bytes(std::span(&constants, 1)));
            if (device->adapter().multiDrawIndirect) l.drawIndexedIndirect(w.buffers->args, b * 20, count, 20);
            else for (std::uint32_t i = 0; i < count; ++i) l.drawIndexedIndirect(w.buffers->args, (b + i) * 20, 1, 20);
            ++stats.drawCalls;
            for (const auto end = b + count; b < end; ++b) {
                if (!w.draws[b]) continue;
                if (options.traceBatches && !w.shadow && !motion) stats.batchItems.push_back(w.itemOf[b]);
                const auto drawn = w.batches[b].end - w.batches[b].first;
                if (mesh->topology == render::Topology::Triangles) stats.inputTriangles += std::size_t(glyphs ? 2u : frame.items[w.itemOf[b]].count / 3) * drawn;
                stats.instances += drawn;
            }
        }
    }
    std::tie(constants.frame, constants.clusters) = lit;
    return {};
}

}  // namespace haniya::renderer::detail
