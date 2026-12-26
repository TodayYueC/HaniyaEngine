// Frame data on the GPU: header, lights, materials and IBL, then culling and light clusters.
#include "Atmosphere.hpp"
#include "CustomPasses.hpp"
#include "FrameRecorder.hpp"
#include "Ibl.hpp"
#include "ViewMath.hpp"

#include <haniya/render/Projection.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace haniya::renderer::detail {

Result<gpu::BufferHandle> FrameRecorder::transient(std::span<const std::byte> data, std::uint64_t size, std::uint32_t usage,
                                                   const char* label) {
    HANIYA_TRY(b, device->createBuffer({std::max<std::uint64_t>(size, 4), usage, gpu::Memory::Device, label}, data));
    list.use(b);
    list.release(b);
    return b;
}

void FrameRecorder::fillHeader() {
    const float ambient[4] = {options.ambient.x, options.ambient.y, options.ambient.z, options.time};
    std::copy(ambient, ambient + 4, header.ambient);
    header.pad[0] = static_cast<std::uint32_t>(frame.key.tick);
    header.pad[1] = width;
    header.pad[2] = height;
    // Directional lights first, so that shading loops over them and then the cluster's list.
    for (int pass = 0; pass < 2; ++pass)
        for (std::uint32_t i = 0; i < frame.lights.size(); ++i)
            if ((frame.lights[i].light.kind == render::LightKind::Directional) == (pass == 0))
                lightOrder.push_back(i);
    const auto directionalCount = static_cast<std::uint32_t>(
        std::count_if(frame.lights.begin(), frame.lights.end(), [](const auto& l) { return l.light.kind == render::LightKind::Directional; }));
    header.lightCount = static_cast<std::uint32_t>(frame.lights.size());
    header.directionalCount = directionalCount;
    header.lampShadows = lampAtlas ? impl.lampShadows->slot : 0;
    header.cascades = std::min(options.shadowCascades, 255u) | impl.nearestSlot << 8;
    // Without an average over frames the pattern of soft shadows has to stand still.
    header.softness = std::clamp(options.shadowSamples, 1u, 65535u) | (temporal ? std::uint32_t(impl.smoothing->draws % 64) : 0u) << 16;
    if (mainView && mainView->view) {
        header.env.fogSunDir[3] = mainView->view->lens.nearPlane;
        header.env.fogSunColor[3] = mainView->view->lens.farPlane;
        header.env.orthographic = render::isParallel(mainView->view->lens) ? 1.0f : 0.0f;
    }
    if (useM2C && options.atmosphere) {
        skyParams = AtmosphereState::resolveSkyParams(*options.atmosphere, frame);
        const auto& f = options.atmosphere->fog;
        header.env.iblFog0[2] = f.enabled ? 1.0f : 0.0f;
        header.env.iblFog0[3] = f.density;
        header.env.fog1[0] = f.start; header.env.fog1[1] = f.end;
        header.env.fog1[2] = f.height; header.env.fog1[3] = f.heightFalloff;
        header.env.fogColor[0] = f.color.x; header.env.fogColor[1] = f.color.y;
        header.env.fogColor[2] = f.color.z; header.env.fogColor[3] = f.sunScatter;
        header.env.fogSunDir[0] = skyParams.sunDir[0]; header.env.fogSunDir[1] = skyParams.sunDir[1]; header.env.fogSunDir[2] = skyParams.sunDir[2];
        header.env.fogSunColor[0] = f.sunColor.x; header.env.fogSunColor[1] = f.sunColor.y; header.env.fogSunColor[2] = f.sunColor.z;
    }
}

Result<std::vector<std::uint64_t>> FrameRecorder::uploadSceneInputs() {
    static const render::ShaderInputs none;
    std::vector<std::uint64_t> seen;  // what the picture of the sky depends on
    if (!activeFog.empty())
        if (const auto& entry = materials->entries.at(activeFog); entry.extraBytes) {
            if (!options.atmosphere) return Error{ErrorCode::MissingInput, "atmosphere.fog", "shader '" + activeFog + "' has inputs, which atmosphere.fog gives"};
            HANIYA_TRY(b, device->createBuffer({entry.extraBytes, gpu::Storage | gpu::TransferDestination, gpu::Memory::Device, "fog inputs"}));
            fogInputs = b;
            list.use(b);
            list.release(b);
            header.env.fogInputs = slotOf(b);
        }
    if (activeSky.empty()) return seen;
    const auto& entry = materials->entries.at(activeSky);
    if (!entry.extraBytes) return seen;
    const auto& inputs = options.atmosphere ? options.atmosphere->sky.inputs : none;
    const std::string path = "atmosphere.sky";
    for (const auto& [name, ref] : inputs.textures)
        if (!ref.target.empty()) return Error{ErrorCode::InvalidValue, path + ".textures." + name, "the sky lights the scene before any pass runs, so it takes textures, not targets"};
    HANIYA_TRY(reads, packInputs(impl, graph, frame, options, inputs, path, entry, {}));
    skyReads = std::move(reads);
    HANIYA_TRY(bytes, inputBytes(impl, graph, frame, options, inputs, path, entry, {}));
    HANIYA_TRY(buffer, transient(bytes, bytes.size(), gpu::Storage, "sky inputs"));
    header.env.skyInputs = slotOf(buffer);
    for (std::size_t i = 0; i < bytes.size(); i += 4) {
        std::uint32_t word;
        std::memcpy(&word, bytes.data() + i, 4);
        seen.push_back(word);
    }
    // A new version of a texture may get the slot of the old one.
    for (const auto& [image, access] : skyReads.texAccesses) seen.push_back(std::uint64_t{graph.texture(image).generation} << 32 | graph.texture(image).index);
    for (const auto& [image, access] : skyReads.bufAccesses) seen.push_back(std::uint64_t{graph.buffer(image).generation} << 32 | graph.buffer(image).index);
    return seen;
}

Status FrameRecorder::uploadFrame() {
    HANIYA_TRY(skySeen, uploadSceneInputs());
    BakedLight light;
    if (useM2C && options.atmosphere) {
        const auto cube = [&](render::TextureHandle texture, const char* path) { return AtmosphereState::resolveCube(*device, *impl.objects, *impl.cache, frame, options, texture, path); };
        if (hasDefaultSky && options.atmosphere->sky.texture) {
            HANIYA_TRY(sky, cube(options.atmosphere->sky.texture, "atmosphere.sky.texture"));
            skyParams.ground[3] = 2;
            skyParams.sunDir[3] = std::bit_cast<float>(sky.slot);
            skyParams.sunColor[3] = std::bit_cast<float>(sky.sampler);
            skyCube = sky.texture;
        }
        if (options.atmosphere->ibl.enabled && options.atmosphere->ibl.irradiance) {
            HANIYA_TRY(irradiance, cube(options.atmosphere->ibl.irradiance, "atmosphere.ibl.irradiance"));
            HANIYA_TRY(reflections, cube(options.atmosphere->ibl.reflections, "atmosphere.ibl.reflections"));
            light = {irradiance, reflections};
        }
        HANIYA_TRY(spb, transient(std::as_bytes(std::span(&skyParams, 1)), sizeof(skyParams), gpu::Storage, "sky params"));
        skyParamsBuf = spb;
    }
    if (useM2C && options.atmosphere && options.atmosphere->ibl.enabled && !impl.ibl)
        impl.ibl = std::make_unique<IblState>(*device, impl.pipes);
    const auto shadowsAt = sizeof(Header) + frame.lights.size() * sizeof(LightGpu);
    std::vector<std::byte> frameData(shadowsAt + shadows.size() * sizeof(ShadowGpu));
    std::copy_n(bytesOf(shadows).data(), bytesOf(shadows).size(), frameData.data() + shadowsAt);
    std::memcpy(frameData.data(), &header, sizeof header);
    for (std::size_t i = 0; i < lightOrder.size(); ++i) {
        const auto& l = frame.lights[lightOrder[i]];
        const bool directional = l.light.kind == render::LightKind::Directional;
        const auto v = directional ? l.direction : l.position;
        LightGpu g{{v.x, v.y, v.z, static_cast<float>(static_cast<int>(l.light.kind))},
                   {l.light.color.x * l.light.intensity, l.light.color.y * l.light.intensity, l.light.color.z * l.light.intensity,
                    l.light.range},
                   {l.direction.x, l.direction.y, l.direction.z, std::cos(l.light.outer)},
                   std::cos(l.light.inner), l.light.layers, l.light.natural ? 1.f : 0.f, shadowsOf.contains(lightOrder[i]) ? shadowsOf.at(lightOrder[i]) : 0u};
        std::memcpy(frameData.data() + sizeof(Header) + i * sizeof(LightGpu), &g, sizeof g);
    }

    // Per-frame buffers belong to the list, which destroys them once it has run.
    if (!packed.extraBytes.empty()) {
        HANIYA_TRY(extraBuf, transient(packed.extraBytes, packed.extraBytes.size(), gpu::Storage, "frame material uniforms"));
        const auto extraSlot = slotOf(extraBuf);
        for (std::size_t i = 0; i < packed.count; ++i) packed.materials[i].extraBuffer = extraSlot;
    }
    HANIYA_TRY(materialBuffer, transient(bytesOf(packed.materials), packed.materials.size() * sizeof(MaterialGpu), gpu::Storage, "frame materials"));
    HANIYA_TRY(frameBuffer, device->createBuffer({std::max<std::uint64_t>(frameData.size(), 4), gpu::Storage | gpu::TransferDestination, gpu::Memory::Device, "frame lights"}));
    list.use(frameBuffer);
    list.release(frameBuffer);
    constants.frame = slotOf(frameBuffer);
    constants.materials = slotOf(materialBuffer);
    if (useM2C && options.atmosphere && options.atmosphere->ibl.enabled) {
        HANIYA_TRY(reads, impl.ibl->prepare(graph, list, *materials, *options.atmosphere, frame, skyParams, skyParamsBuf,
                                            activeSky, skyCube, light, skySeen, skyReads, options.ambient, constants.frame, header.env, stats));
        iblReads = std::move(reads);
        std::memcpy(frameData.data(), &header, sizeof header);
    }
    if (skyCube) iblReads.push_back(graph.importTexture(skyCube, "atmosphere.sky"));
    if (auto up = device->upload(frameBuffer, frameData); std::holds_alternative<Error>(up))
        return std::get<Error>(up);
    canvasFrame = constants.frame;
    if (width != desc.width || height != desc.height) {
        header.pad[1] = desc.width;
        header.pad[2] = desc.height;
        std::memcpy(frameData.data(), &header, sizeof header);
        HANIYA_TRY(canvas, transient(frameData, frameData.size(), gpu::Storage, "canvas frame"));
        canvasFrame = slotOf(canvas);
    }
    for (const auto* mesh : meshes) {
        list.use(mesh->buffer);
        list.use(mesh->indices.buffer);
    }
    for (const auto* t : packed.textures)
        list.use(t->texture);
    for (const auto* bObj : packed.buffers)
        list.use(bObj->buffer);
    for (const auto& b : frame.buffers)
        if (const auto* obj = impl.objects->find(impl.cache->object(b.handle, b.version)); obj && obj->buffer)
            list.use(obj->buffer);
    return {};
}

Status FrameRecorder::uploadPlan(Work& w) {
    const auto count = static_cast<std::uint32_t>(w.records.size() / 4);
    const std::uint32_t blocks = (count + cullGroup - 1) / cullGroup;
    auto b = std::make_unique<Renderer::Impl::Buffers>();
    b->device = device;
    auto allocate = [&](gpu::BufferHandle& handle, std::uint64_t bytes, const char* label,
                        std::span<const std::byte> data = {}, std::uint32_t extra = 0) -> Status {
        HANIYA_TRY(created, device->createBuffer({bytes, gpu::Storage | extra, gpu::Memory::Device, label}, data));
        handle = created;
        return {};
    };
    if (auto e = allocate(b->records, count * 16ull, "view records", bytesOf(w.records))) return *e;
    if (auto e = allocate(b->batches, bytesOf(w.batches).size(), "view batches", bytesOf(w.batches))) return *e;
    if (auto e = allocate(b->scratch, (count + blocks + 1) * 4ull, "view cull scratch")) return *e;
    if (auto e = allocate(b->visible, count * 16ull, "view visible")) return *e;
    if (auto e = allocate(b->args, w.batches.size() * 20ull, "view draws", {}, gpu::Indirect)) return *e;
    if (!w.glyphs.empty())
        if (auto e = allocate(b->glyphs, bytesOf(w.glyphs).size(), "view glyphs", bytesOf(w.glyphs))) return *e;
    if (!w.clusters.empty()) {
        w.clusters.resize(count * 2ull, noTexture);
        if (auto e = allocate(b->clusters, count * 8ull, "view clusters", bytesOf(w.clusters))) return *e;
    }
    w.buffers = std::move(b);
    return {};
}

// GPU culling: flag the records inside each view's frustum, prefix-sum them per block, then compact
// the visible slots in draw order and write one indirect draw per batch.
Status FrameRecorder::cull() {
    std::vector<float> planes;
    const auto view = [&](const float (&rows)[4][4], const std::array<float, 4>& detail) {
        const auto at = planes.size();
        planes.resize(at + cullViewFloats);
        if (options.frustumCulling) planesOf(rows, reinterpret_cast<float(*)[4]>(planes.data() + at));
        std::ranges::copy(detail, planes.data() + at + 24);
    };
    for (const auto& w : works) view(w.rows, w.detail);
    for (const auto& w : works)
        for (const auto& face : w.faces) view(face.rows, face.detail);
    if (planes.empty()) return {};
    HANIYA_TRY(planeBuffer, transient(bytesOf(planes), planes.size() * sizeof(float), gpu::Storage, "frame frustums"));
    std::vector<CullConstants> culls;
    for (std::size_t v = 0; v < works.size(); ++v) {
        auto& w = works[v];
        if (w.records.empty())
            continue;
        if (!w.buffers)
            if (auto e = uploadPlan(w)) return e;
        auto& b = *w.buffers;
        for (const auto* handle : b.all())
            if (*handle) list.use(*handle);
        w.visible = slotOf(b.visible);
        culls.push_back({slotOf(planeBuffer), w.faces.empty() ? static_cast<std::uint32_t>(v) : noTexture, slotOf(b.records), impl.sceneSlot, slotOf(b.scratch), w.visible,
                         slotOf(b.args), slotOf(b.batches), static_cast<std::uint32_t>(w.records.size() / 4), static_cast<std::uint32_t>(w.batches.size()), w.levels, b.clusters ? slotOf(b.clusters) : noTexture});
    }
    if (culls.empty()) return {};
    finishPhase(stats.viewsMs);
    list.timestamp("prepare");
    HANIYA_TRY(cullPasses, impl.cullPipelines());
    for (int phase = 0; phase < 3; ++phase) {
        list.setPipeline(cullPasses[phase]);
        for (const auto& c : culls) {
            list.pushConstants(std::as_bytes(std::span(&c, 1)));
            const std::uint32_t blocks = (c.count + cullGroup - 1) / cullGroup;
            ++stats.dispatches;
            if (phase == 0)
                list.dispatch(blocks);
            else if (phase == 1)
                list.dispatch(1);
            else
                list.dispatch(std::max(blocks, (c.batchCount + cullGroup - 1) / cullGroup));
        }
        list.barrier();
    }
    list.timestamp("cull");
    finishPhase(stats.commandsMs);
    return {};
}

// Clustered lighting: one view record per camera, and its cluster light lists built on the GPU.
Status FrameRecorder::cluster() {
    std::vector<ViewGpu> viewData;
    std::vector<const render::ViewItem*> viewOf;
    for (auto& w : works) {
        if (w.shadow)
            continue;
        auto at = std::find(viewOf.begin(), viewOf.end(), w.view);
        w.viewIndex = static_cast<std::uint32_t>(at - viewOf.begin());
        if (at != viewOf.end())
            continue;
        viewOf.push_back(w.view);
        const auto& lens = w.view->lens;
        const auto inv = w.view->world.inverse().value_or(render::Affine{});
        ViewGpu v{};
        const float rows[3][4] = {{inv.axis[0].x, inv.axis[1].x, inv.axis[2].x, inv.origin.x},
                                  {inv.axis[0].y, inv.axis[1].y, inv.axis[2].y, inv.origin.y},
                                  {inv.axis[0].z, inv.axis[1].z, inv.axis[2].z, inv.origin.z}};
        std::memcpy(v.rows, rows, sizeof rows);
        // Tiles of the picture are boxes in view space for every matrix that only scales and moves across the axis.
        const auto p = render::projectionOf(lens, w.aspect);
        const bool parallel = render::isParallel(lens);
        const int middle = parallel ? 3 : 2;
        const bool upright = p[0] > 0 && p[5] > 0 && !p[1] && !p[4] && !p[5 - middle] && !p[9 - middle];
        const bool plain = !p[12] && !p[13] && p[14] == (parallel ? 0.f : -1.f) && p[15] == (parallel ? 1.f : 0.f);
        if (upright && plain) {
            const float side = parallel ? -1.f : 1.f;
            v.lens[0] = 1 / p[0], v.lens[1] = 1 / p[5];
            v.lens[2] = side * p[middle] / p[0], v.lens[3] = side * p[4 + middle] / p[5];
        }
        v.depth[0] = lens.nearPlane;
        v.depth[1] = lens.farPlane;
        v.depth[3] = parallel ? 1.0f : 0.0f;
        const float viewport[4] = {static_cast<float>(w.rect.x), static_cast<float>(w.rect.y), static_cast<float>(w.rect.width),
                                   static_cast<float>(w.rect.height)};
        std::copy(viewport, viewport + 4, v.viewport);
        v.base = static_cast<std::uint32_t>(viewData.size()) * clustersPerView;
        viewData.push_back(v);
    }
    const bool clustered = options.clusteredLights && !ids && !viewData.empty() && header.directionalCount < frame.lights.size();
    constants.views = constants.clusters = noTexture;
    const std::array<std::byte, 4> zero{};
    if (clustered) {
        HANIYA_TRY(views, transient(bytesOf(viewData), viewData.size() * sizeof(ViewGpu), gpu::Storage, "frame views"));
        HANIYA_TRY(lists, transient(zero, 4 + std::uint64_t{clustersPerView} * clusterLights * 4 * viewData.size(),
                                    gpu::Storage | gpu::TransferSource, "cluster lights"));
        finishPhase(stats.viewsMs);
        HANIYA_TRY(clusterPass, impl.clusterPipeline());
        constants.views = slotOf(views);
        list.setPipeline(clusterPass);
        for (std::uint32_t v = 0; v < viewData.size(); ++v) {
            const ClusterConstants c{constants.frame, constants.views, slotOf(lists), v, header.lightCount, header.directionalCount, 0, 0};
            list.pushConstants(std::as_bytes(std::span(&c, 1)));
            ++stats.dispatches;
            list.dispatch((clustersPerView + 63) / 64);
        }
        list.barrier();
        if (options.clusterOverflow)
            list.copyBuffer(lists, 0, options.clusterOverflow, 0, 4);
        constants.clusters = slotOf(lists);
        list.timestamp("cluster");
    } else {
        if (options.clusterOverflow) {
            HANIYA_TRY(empty, transient(zero, 4, gpu::TransferSource, "no cluster overflow"));
            list.copyBuffer(empty, 0, options.clusterOverflow, 0, 4);
        }
        finishPhase(stats.viewsMs);
    }
    return {};
}

}  // namespace haniya::renderer::detail
