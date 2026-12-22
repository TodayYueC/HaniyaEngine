// The stages of one frame, and the passes that draw it.
#include "FrameRecorder.hpp"
#include "CustomPasses.hpp"

#include <algorithm>

namespace haniya::renderer::detail {

namespace {
bool colourTarget(gpu::Format f) {
    using gpu::Format;
    return isUnorm(f) || f == Format::RGBA8Srgb || f == Format::BGRA8Srgb || f == Format::RGBA16Float || f == Format::RGBA32Float;
}
}  // namespace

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
    if (!impl.depth || impl.depthWidth != width || impl.depthHeight != height) {
        if (impl.depth)
            device->destroy(impl.depth);
        impl.depth = {};
        HANIYA_TRY(created, device->createTexture({width, height, gpu::Format::D32Float,
                                                   gpu::DepthTarget | gpu::Sampled | gpu::CopySource, "renderer depth"}));
        impl.depth = created;
        impl.depthWidth = width;
        impl.depthHeight = height;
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
                (it->second.mode == ShaderMode::Hooks && hasHook(it->second.hooks, ShaderHook::Sky)))
                pushFallback("shader." + material.shader);
        }
    if (!ids && !options.skyShader.empty()) {
        const auto it = materials->entries.find(options.skyShader);
        if (it != materials->entries.end() && it->second.mode == ShaderMode::Hooks && hasHook(it->second.hooks, ShaderHook::Sky))
            activeSky = options.skyShader;
        else
            pushFallback("shader." + options.skyShader);
    }
    if (!ids && !options.fogShader.empty()) {
        const auto it = materials->entries.find(options.fogShader);
        if (it != materials->entries.end() && it->second.mode == ShaderMode::Hooks &&
            hasHook(it->second.hooks, ShaderHook::Fog) && it->second.extraBytes == 0 && materials->fogCompiler)
            activeFog = options.fogShader;
        else
            pushFallback("shader." + options.fogShader);
    }
    useM2C = !ids && (options.atmosphere.has_value() || !options.pipeline.empty());
    hasDefaultSky = !ids && activeSky.empty() && options.atmosphere.has_value() && options.atmosphere->sky.mode != SkyMode::None;
    const bool plain = !ids && !useM2C && activeSky.empty() && activeFog.empty();
    unlit = plain && std::all_of(frame.materials.begin(), frame.materials.end(),
                                 [](const auto& m) { return m.second.unlit && m.second.shader.empty(); });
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
    HANIYA_TRY(slots, impl.updateScene(frame, list, stats));
    itemSlots = slots;
    constants.instances = impl.sceneSlot;
    finishPhase(stats.residentMs);
    list.timestamp("resident");

    if (auto e = planViews()) return *e;
    planCascades();
    works.resize(workCount);
    fillHeader();
    if (auto e = uploadFrame()) return *e;
    if (auto e = cull()) return *e;
    if (auto e = cluster()) return *e;

    auto ran = useM2C ? recordPipeline() : recordBasic();
    impl.pool.endFrame();
    if (auto* error = std::get_if<Error>(&ran)) return *error;
    if (options.depthReadback) list.copyTextureToBuffer(impl.depth, options.depthReadback);
    stats.passes = std::get<std::vector<std::string>>(std::move(ran));
    finishPhase(stats.commandsMs);
    return std::move(stats);
}

// Atmosphere or custom passes: the M2-C graph.
Result<std::vector<std::string>> FrameRecorder::recordPipeline() {
    HANIYA_TRY(linSmp, impl.linearSampler());
    PipelineRunContext pctx{
        frame, list, target, desc, options, stats, packed, effects, shadowLight, constants.frame,
        skyParamsBuf, skyParams, activeSky, linSmp, mainView, hasCanvas(),
        !iblReads.empty(), std::move(iblReads), &graph,
        [&](gpu::CommandList& l, gpu::TextureHandle shTex) -> Status {
            l.beginPass({{}, gpu::DepthAttachment{shTex, 1.0f}});
            auto d = drawWorks(l, Which::Shadow, desc.format, false, {}, noTexture);
            l.endPass();
            return d;
        },
        [&](gpu::CommandList& l, gpu::TextureHandle colTex, gpu::TextureHandle depTex,
            gpu::Format fmt, bool enc, bool doOpaque, bool doTransparent, bool inlineCanvas, std::uint32_t sm) -> Status {
            const bool clearPass = doOpaque;
            const auto clr = clearOf(!enc);
            l.beginPass({{{colTex, clearPass ? std::optional<std::array<float, 4>>(clr) : std::nullopt}},
                         gpu::DepthAttachment{depTex, clearPass ? std::optional<float>(1.0f) : std::nullopt}});
            const Which w = (doOpaque && doTransparent) ? (inlineCanvas ? Which::All : Which::ThreeD)
                          : doOpaque ? Which::OpaqueOnly : Which::TransparentOnly;
            auto d = drawWorks(l, w, fmt, enc, clr, sm);
            l.endPass();
            return d;
        },
        [&](gpu::CommandList& l, std::size_t pi, gpu::TextureHandle colTex, gpu::TextureHandle depTex,
            gpu::Format fmt, bool enc, std::uint32_t sm) -> Status {
            const auto& p = options.pipeline.passes[pi];
            const auto clr = p.clearColor ? std::array<float, 4>{p.clearColor->r, p.clearColor->g, p.clearColor->b, p.clearColor->a}
                                          : clearOf(!enc);
            l.beginPass({{{colTex, clr}}, gpu::DepthAttachment{depTex, 1.0f}});
            auto d = drawWorks(l, Which::Offscreen, fmt, enc, clr, sm, pi);
            l.endPass();
            return d;
        },
        [&](gpu::CommandList& l, gpu::TextureHandle colTex, gpu::TextureHandle depTex) -> Status {
            l.beginPass({{{colTex, std::nullopt}}, gpu::DepthAttachment{depTex, std::nullopt}});
            auto d = drawWorks(l, Which::Canvas, desc.format, unorm, clearOf(false), noTexture);
            l.endPass();
            return d;
        },
    };
    return recordPipelineGraph(impl, pctx);
}

// Shadows, scene, effects and canvas without M2-C features.
Result<std::vector<std::string>> FrameRecorder::recordBasic() {
    const bool post = !ids && options.threeD && !effects.empty();
    Graph basic;
    const auto finalImage = basic.import(target);
    const auto depthImage = basic.import(impl.depth);
    const gpu::TextureDesc hdr{width, height, gpu::Format::RGBA16Float, gpu::RenderTarget | gpu::Sampled, "scene colour"};
    const auto sceneImage = post ? basic.create(hdr) : finalImage;
    std::vector<GraphTexture> sceneReads;
    GraphTexture shadowImage;
    if (shadowLight != UINT32_MAX) {
        shadowImage = basic.create({cascadeCount * options.shadowSize, options.shadowSize, gpu::Format::D32Float,
                                    gpu::DepthTarget | gpu::Sampled, "shadow cascades"});
        sceneReads.push_back(shadowImage);
        basic.pass("shadows", {}, {shadowImage}, [&](gpu::CommandList& l) -> Status {
            l.beginPass({{}, gpu::DepthAttachment{basic[shadowImage], 1.0f}});
            auto drawn = drawWorks(l, Which::Shadow, desc.format, false, {}, noTexture);
            l.endPass();
            return drawn;
        });
    }
    basic.pass(ids ? "ids" : post ? "scene" : "frame", sceneReads, {sceneImage, depthImage}, [&](gpu::CommandList& l) -> Status {
        std::uint32_t shadowMap = noTexture;
        if (shadowImage) {
            HANIYA_TRY(slot, device->bindless(basic[shadowImage]));
            shadowMap = slot;
        }
        const auto clear = clearOf(post);
        l.beginPass({{{basic[sceneImage], clear}}, gpu::DepthAttachment{impl.depth, 1.0f}});
        auto drawn = drawWorks(l, post ? Which::ThreeD : Which::All, post ? hdr.format : desc.format, !post && unorm, clear, shadowMap);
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
                l.beginPass({{{target, std::nullopt}}, gpu::DepthAttachment{impl.depth, std::nullopt}});
                auto drawn = drawWorks(l, Which::Canvas, desc.format, unorm, clearOf(false), noTexture);
                l.endPass();
                return drawn;
            });
    }
    return basic.execute(list, impl.pool);
}

}  // namespace haniya::renderer::detail
