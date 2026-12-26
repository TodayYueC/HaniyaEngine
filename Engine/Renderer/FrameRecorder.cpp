// The stages of one frame, and the passes that draw it.
#include "FrameRecorder.hpp"
#include "CustomPasses.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace haniya::renderer::detail {

namespace {
bool colourTarget(gpu::Format f) {
    using gpu::Format;
    return isUnorm(f) || isSrgb(f) || f == Format::RGBA16Float || f == Format::RGBA32Float;
}
}  // namespace

bool allUnlit(const render::Frame& frame) {
    return !frame.materials.empty() && std::ranges::all_of(frame.materials, [](const auto& m) { return m.second.unlit && m.second.shader.empty(); });
}

void FrameRecorder::finishPhase(double& ms) {
    if (!options.measureCpu) return;
    const auto now = Clock::now();
    ms += std::chrono::duration<double, std::milli>(now - phaseStart).count();
    phaseStart = now;
}

Status FrameRecorder::prepareTarget() {
    HANIYA_TRY(described, device->describe(target));
    desc = described;
    if (!(desc.usage & gpu::RenderTarget))
        return Error{ErrorCode::InvalidValue, "renderer.target", "texture '" + desc.label + "' is not a render target"};
    if (ids ? desc.format != gpu::Format::R32Uint : !colourTarget(desc.format))
        return Error{ErrorCode::InvalidValue, "renderer.target",
                     ids ? "pick ids need an R32Uint target" : "colour needs an 8-bit, 16-bit or 32-bit float RGBA target"};
    width = desc.width;
    height = desc.height;
    unorm = isUnorm(desc.format);
    if (!ids && options.threeD) {
        const auto& adapter = device->adapter();
        samples = options.antialias.samples;
        if (!std::has_single_bit(samples) || !(adapter.sampleCounts & samples))
            return Error{ErrorCode::GpuFeature, "renderer.antialias.samples", std::to_string(samples) + " samples; " + adapter.name +
                                                                                  " has " + gpu::sampleCountText(adapter.sampleCounts)};
        temporal = options.antialias.temporal;
        const double w = std::max(1., std::round(double(width) * options.renderScale)), h = std::max(1., std::round(double(height) * options.renderScale));
        if (!(options.renderScale > 0) || !(std::max(w, h) <= adapter.maxTextureSize))
            return Error{ErrorCode::OutOfRange, "renderer.renderScale",
                         "render scale " + std::to_string(options.renderScale) + " must be positive and keep the image within " +
                             std::to_string(adapter.maxTextureSize) + " pixels"};
        width = static_cast<std::uint32_t>(w);
        height = static_cast<std::uint32_t>(h);
    }
    depth = &impl.depths[ids && options.threeD && options.renderScale != 1 ? 1 : 0];
    const auto wants = [](const render::PixelState& p) { return p.stencil.has_value(); };
    const bool stencil = std::ranges::any_of(frame.materials, [&](const auto& m) { return wants(m.second.pixels); }) ||
                         std::ranges::any_of(options.pipeline.passes, [&](const auto& p) { return wants(p.pixels); });
    const auto format = ids ? depth->format : stencil ? gpu::Format::D32FloatS8 : gpu::Format::D32Float;
    if (!depth->texture || depth->width != width || depth->height != height || depth->format != format) {
        if (depth->texture)
            device->destroy(depth->texture);
        *depth = {};
        HANIYA_TRY(created, device->createTexture({width, height, format,
                                                   gpu::DepthTarget | gpu::Sampled | gpu::CopySource, "renderer depth"}));
        *depth = {created, width, height, format};
    }
    return {};
}

void FrameRecorder::resolveShaders() {
    auto pushFallback = [&](const std::string& tag) {
        if (std::find(stats.fallbacks.begin(), stats.fallbacks.end(), tag) == stats.fallbacks.end())
            stats.fallbacks.push_back(tag);
    };
    if (!ids)
        for (const auto& [handle, material] : frame.materials) {
            if (material.shader.empty()) continue;
            const auto it = materials->entries.find(material.shader);
            if (it == materials->entries.end() ||
                (it->second.mode == ShaderMode::Hooks && (hasHook(it->second.hooks, ShaderHook::Sky) || hasHook(it->second.hooks, ShaderHook::Output))))
                pushFallback("shader." + material.shader);
        }
    std::string skyShader = options.skyShader, fogShader = options.fogShader;
    if (options.atmosphere) {
        if (skyShader.empty()) skyShader = options.atmosphere->sky.shader;
        if (fogShader.empty() && options.atmosphere->fog.enabled) fogShader = options.atmosphere->fog.shader;
    }
    if (!ids && !skyShader.empty()) {
        const auto it = materials->entries.find(skyShader);
        if (it != materials->entries.end() && it->second.mode == ShaderMode::Hooks && hasHook(it->second.hooks, ShaderHook::Sky))
            activeSky = skyShader;
        else
            pushFallback("shader." + skyShader);
    }
    if (!ids && !fogShader.empty()) {
        const auto it = materials->entries.find(fogShader);
        if (it != materials->entries.end() && it->second.mode == ShaderMode::Hooks &&
            hasHook(it->second.hooks, ShaderHook::Fog))
            activeFog = fogShader;
        else
            pushFallback("shader." + fogShader);
    }
    const bool smoothed = !ids && options.threeD && (options.antialias.any() || width != desc.width || height != desc.height);
    useM2C = !ids && (options.atmosphere.has_value() || !options.pipeline.empty() || smoothed ||
                      std::ranges::any_of(options.reads, [](const ReadRequest& r) { return r.target == "sceneColor"; }));
    stats.reads.resize(options.reads.size());
    hasDefaultSky = !ids && activeSky.empty() && options.atmosphere.has_value() && (options.atmosphere->sky.texture || options.atmosphere->sky.mode != SkyMode::None);
    const bool plain = !ids && !useM2C && activeSky.empty() && activeFog.empty();
    unlit = plain && allUnlit(frame);
    // Effects that exist run on the 3D image; missing ones are reported and left out.
    if (!ids)
        for (const auto& name : options.effects) {
            if (materials->effects.contains(name))
                effects.push_back(name);
            else
                pushFallback("effect." + name);
        }
}

// Device objects of every item that may be drawn; a missing one means the frame was not prepared.
Status FrameRecorder::resolveMeshes() {
    meshes.resize(frame.meshes.size());
    for (std::size_t i = 0; i < meshes.size(); ++i) {
        meshes[i] = impl.objects->find(impl.cache->object(frame.meshes[i].first, frame.meshSources[i].version));
        if (!meshes[i] || !meshes[i]->buffer)
            return Error{ErrorCode::StaleHandle, "device", "frame " + std::to_string(frame.key.frame) + " was not prepared"};
    }
    std::vector<Renderer::Impl::Place> places;
    places.reserve(meshes.size());
    for (std::size_t i = 0; i < meshes.size(); ++i) {
        const auto& m = *meshes[i];
        places.push_back({m.indices.buffer, m.indices.offset, m.bufferSlot, m.vertexBase, frame.meshSources[i].data->levels.size()});
    }
    if (places != impl.places) {
        impl.places = std::move(places);
        ++impl.placed;
    }
    return {};
}

bool FrameRecorder::hasCanvas() const {
    return std::any_of(works.begin(), works.end(), [](const Work& w) { return w.canvas; });
}

Result<Stats> FrameRecorder::run() {
    if (auto e = prepareTarget()) return *e;
    list.timestamp("start");
    resolveShaders();
    if (useM2C && options.atmosphere)
        if (auto e = AtmosphereState::validate(*options.atmosphere)) return *e;
    if (auto e = resolveMeshes()) return *e;
    HANIYA_TRY(materialData, impl.packMaterials(frame, 0));
    packed = std::move(materialData);

    if (options.measureCpu) phaseStart = Clock::now();
    placePoses();
    HANIYA_TRY(slots, impl.updateScene(frame, list, stats));
    itemSlots = slots;
    constants.instances = impl.sceneSlot;
    finishPhase(stats.residentMs);
    list.timestamp("resident");

    if (temporal) {
        if (auto e = beginTemporal()) return *e;
    } else if (!ids && impl.smoothing) {
        impl.smoothing->forget();
    }
    if (auto e = planViews()) return *e;
    if (auto e = planCascades()) return *e;
    if (auto e = planLamps()) return *e;
    for (std::size_t i = workCount; i < works.size(); ++i) retire(works[i]);
    works.resize(workCount);
    if (!shadows.empty() && !impl.nearest) {
        HANIYA_TRY(created, device->createSampler({gpu::Filter::Nearest, gpu::Filter::Nearest, gpu::AddressMode::Clamp, 1.0f, "shadow sampler"}));
        impl.nearest = created;
        impl.nearestSlot = std::get<std::uint32_t>(device->bindless(created));
    }
    fillHeader();
    if (auto e = uploadPoses()) return *e;
    if (auto e = uploadFrame()) return *e;
    if (temporal)
        if (auto e = uploadMotion()) return *e;
    if (auto e = cull()) return *e;
    if (auto e = cluster()) return *e;

    auto ran = useM2C ? recordPipeline() : recordBasic();
    impl.pool.endFrame();
    if (auto* error = std::get_if<Error>(&ran)) {
        for (const auto& read : stats.reads)
            if (read.buffer) (void)device->destroy(read.buffer);
        return *error;
    }
    if (options.depthReadback && width == desc.width && height == desc.height) list.copyTextureToBuffer(depth->texture, options.depthReadback);
    recordReads();
    stats.passes = std::get<std::vector<std::string>>(std::move(ran));
    finishPhase(stats.commandsMs);
    return std::move(stats);
}

// Atmosphere or custom passes: the M2-C graph.
Result<std::vector<std::string>> FrameRecorder::recordPipeline() {
    HANIYA_TRY(linSmp, impl.linearSampler());
    PipelineRunContext pctx{
        frame, list, target, desc, options, stats, packed, effects, cascadeWidth, cascadeHeight, lampAtlas, constants, works,
        skyParamsBuf, skyParams, activeSky, activeFog, fogInputs, skyReads, linSmp, mainView, hasCanvas(),
        !iblReads.empty(), std::move(iblReads), &graph,
        [&](gpu::CommandList& l, gpu::TextureHandle shTex) -> Status {
            l.beginPass({{}, gpu::DepthAttachment{shTex, 1.0f}});
            auto d = drawWorks(l, Which::Shadow, {desc.format, false, 1, gpu::Format::D32Float}, {}, noTexture);
            l.endPass();
            return d;
        },
        lampsToDraw() ? std::function([&](gpu::CommandList& l) { return drawLampMaps(l); }) : nullptr,
        [&](bool linear) { return clearOf(linear); },
        [&](gpu::CommandList& l, const SceneDraw& d, std::optional<std::size_t> pass) -> Status {
            l.beginPass(d.into);
            const PassShape shape{d.format, d.encode, d.samples, depth->format, d.queue, d.background, d.sky, d.keepDepth, d.output ? &*d.output : nullptr, d.inputs};
            auto drawn = drawWorks(l, pass ? Which::Offscreen : d.canvas ? Which::All : Which::ThreeD, shape, d.clear, d.shadowMap, pass.value_or(SIZE_MAX));
            l.endPass();
            return drawn;
        },
        [&](gpu::CommandList& l, gpu::TextureHandle colTex) -> Status {
            l.beginPass({{{colTex, std::nullopt}}, std::nullopt});
            auto d = drawWorks(l, Which::Canvas, {desc.format, unorm}, clearOf(false), noTexture);
            l.endPass();
            return d;
        },
        {},
        temporalViews,
        *depth,
        samples,
        width,
        height,
    };
    if (motionAnything)
        pctx.drawMotion = [&](gpu::CommandList& l, gpu::TextureHandle motion, gpu::TextureHandle depTex) -> Status {
            l.beginPass({{{motion, std::array<float, 4>{}}}, gpu::DepthAttachment{depTex, std::nullopt}});
            auto d = drawWorks(l, Which::Motion, {gpu::Format::RGBA16Float, false, 1, depth->format}, {}, motionSlot);
            l.endPass();
            return d;
        };
    return recordPipelineGraph(impl, pctx);
}

// Shadows, scene, effects and canvas without M2-C features.
Result<std::vector<std::string>> FrameRecorder::recordBasic() {
    const bool post = !ids && options.threeD && !effects.empty();
    Graph basic;
    const auto finalImage = basic.import(target);
    const auto depthImage = basic.import(depth->texture);
    const gpu::TextureDesc hdr{width, height, gpu::Format::RGBA16Float, gpu::RenderTarget | gpu::Sampled, "scene colour"};
    const auto sceneImage = post ? basic.create(hdr) : finalImage;
    std::vector<GraphTexture> sceneReads;
    GraphTexture shadowImage;
    if (cascadeWidth) {
        shadowImage = basic.create({cascadeWidth, cascadeHeight, gpu::Format::D32Float, gpu::DepthTarget | gpu::Sampled, "shadow cascades"});
        sceneReads.push_back(shadowImage);
        basic.pass("shadows", {}, {shadowImage}, [&](gpu::CommandList& l) -> Status {
            l.beginPass({{}, gpu::DepthAttachment{basic[shadowImage], 1.0f}});
            auto drawn = drawWorks(l, Which::Shadow, {desc.format, false, 1, gpu::Format::D32Float}, {}, noTexture);
            l.endPass();
            return drawn;
        });
    }
    if (lampAtlas) {
        const auto lamps = basic.import(lampAtlas);
        sceneReads.push_back(lamps);
        if (!shadowImage) shadowImage = lamps;
        if (lampsToDraw()) basic.pass("lamp shadows", {}, {lamps}, [&](gpu::CommandList& l) { return drawLampMaps(l); });
    }
    basic.pass(ids ? "ids" : post ? "scene" : "frame", sceneReads, {sceneImage, depthImage}, [&](gpu::CommandList& l) -> Status {
        std::uint32_t shadowMap = noTexture;
        if (shadowImage) {
            HANIYA_TRY(slot, device->bindless(basic[shadowImage]));
            shadowMap = slot;
        }
        const auto clear = clearOf(post || !unorm);
        l.beginPass({{{basic[sceneImage], clear}}, gpu::DepthAttachment{depth->texture, 1.0f}});
        auto drawn = drawWorks(l, post ? Which::ThreeD : Which::All, {post ? hdr.format : desc.format, !post && unorm, 1, depth->format}, clear, shadowMap);
        l.endPass();
        return drawn;
    });
    if (post) {
        auto source = sceneImage;
        for (std::size_t k = 0; k < effects.size(); ++k) {
            const bool last = k + 1 == effects.size();
            const auto destination = last ? finalImage : basic.create(hdr);
            basic.pass("effect " + effects[k], {source}, {destination}, [&, k, last, source, destination](gpu::CommandList& l) -> Status {
                HANIYA_TRY(handle, impl.effectPipeline(effects[k], last ? desc.format : hdr.format));
                HANIYA_TRY(sampler, impl.linearSampler());
                HANIYA_TRY(image, device->bindless(basic[source]));
                l.beginPass({{{basic[destination], std::nullopt}}, std::nullopt});
                l.setPipeline(handle);
                const EffectConstants c{image, sampler, last && unorm, 0, {1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height)}, {}};
                l.pushConstants(std::as_bytes(std::span(&c, 1)));
                l.draw(3);
                ++stats.inputTriangles;
                l.endPass();
                ++stats.drawCalls;
                return {};
            });
            source = destination;
        }
        if (hasCanvas())
            basic.pass("canvas", {}, {finalImage, depthImage}, [&](gpu::CommandList& l) -> Status {
                l.beginPass({{{target, std::nullopt}}, gpu::DepthAttachment{depth->texture, std::nullopt}});
                auto drawn = drawWorks(l, Which::Canvas, {desc.format, unorm, 1, depth->format}, clearOf(false), noTexture);
                l.endPass();
                return drawn;
            });
    }
    return basic.execute(list, impl.pool);
}

}  // namespace haniya::renderer::detail
