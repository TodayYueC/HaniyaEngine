// The M2-C frame: named targets, shadows, scene (optionally split around AfterOpaque), effects,
// bloom and tone mapping, then the canvas, with user passes in their slots between them.
#include "PipelineGraph.hpp"

#include <algorithm>
#include <set>

namespace haniya::renderer::detail {
namespace {

// Names, dispatch sizes: what a pass gets wrong regardless of where it runs.
Status validatePasses(const RenderPipelineDesc& pipeline, const std::array<std::uint32_t, 3>& limits) {
    std::set<std::string> names;
    for (const auto& p : pipeline.passes) {
        const std::string path = "pipeline.pass." + p.name;
        if (p.name.empty()) return Error{ErrorCode::InvalidValue, "pipeline.pass", "pass name cannot be empty"};
        if (!names.insert(p.name).second)
            return Error{ErrorCode::Conflict, path, "duplicate pass name '" + p.name + "'"};
        if (p.kind == PassKind::Compute)
            for (int i = 0; i < 3; ++i)
                if (p.dispatch[i] == 0 || p.dispatch[i] > limits[i])
                    return Error{ErrorCode::OutOfRange, path + ".dispatch", "dispatch dimensions out of range"};
    }
    return {};
}

}  // namespace

Status PipelineGraphBuilder::build() {
    const bool useAtm = opt.atmosphere.has_value();
    finalImage = graph.importTexture(ctx.target, "final");
    depthImage = graph.importTexture(impl.depth, "sceneDepth");
    HANIYA_TRY(targets, registerPipelineTargets(graph, opt.pipeline, width, height));
    namedTargets = std::move(targets);
    if (auto e = validatePasses(opt.pipeline, impl.device->dispatchLimits())) return e;

    const auto& passes = opt.pipeline.passes;
    const auto hasSlot = [&](PassSlot slot) {
        return std::any_of(passes.begin(), passes.end(), [&](const auto& p) { return p.slot == slot; });
    };
    const bool needIntermediate = useAtm || !ctx.effects.empty() ||
        std::any_of(passes.begin(), passes.end(), [&](const auto& p) {
            // Passes write linear colour, which an UNORM target cannot take without the final encode.
            return readsSceneColor(p) || readsSceneDepth(p) || isLegacyEffect(p) || (unorm && targetsSceneColor(p));
        });
    // The canvas stays on top: once anything runs after the opaque scene, it gets its own last pass.
    const bool canvasLast = needIntermediate ||
        std::any_of(passes.begin(), passes.end(), [](const auto& p) { return p.slot >= PassSlot::AfterOpaque; });

    // Linear colour either way; 8 bits only suffice with sRGB steps.
    const gpu::Format sceneFmt = useAtm && !opt.atmosphere->hdr ? gpu::Format::RGBA8Srgb : gpu::Format::RGBA16Float;
    const gpu::TextureDesc sceneDesc{width, height, sceneFmt, gpu::RenderTarget | gpu::Sampled, "scene colour"};
    currentColor = needIntermediate ? graph.createTexture("sceneColor", sceneDesc) : finalImage;
    if (needIntermediate) currentColorFmt = sceneFmt;
    if (ctx.hasIbl && ctx.stats.iblRebuilds > 0) barrierAfter = {"ibl"};

    if (auto e = emitSlot(PassSlot::Offscreen)) return e;
    if (auto e = emitSlot(PassSlot::BeforeShadow)) return e;
    if (auto e = addShadows()) return e;
    if (auto e = emitSlot(PassSlot::BeforeOpaque)) return e;
    if (auto e = addScene(needIntermediate, hasSlot(PassSlot::AfterOpaque), canvasLast)) return e;
    if (auto e = emitSlot(PassSlot::AfterTransparent)) return e;
    if (auto e = emitSlot(PassSlot::BeforePost)) return e;
    const bool hasAfterPost = hasSlot(PassSlot::AfterPost);
    if (auto e = addEffects(sceneDesc, !useAtm && !hasAfterPost)) return e;
    if (auto e = addPost(hasAfterPost)) return e;

    if (ctx.hasCanvas && canvasLast) {
        PassNode canvas;
        canvas.name = "canvas";
        canvas.textures = {{finalImage, GraphAccess::ColorWrite}, {depthImage, GraphAccess::DepthWrite}};
        canvas.after = barrierAfter;
        canvas.run = [this](gpu::CommandList& l) -> Status {
            return ctx.drawCanvas(l, graph.texture(finalImage), graph.texture(depthImage));
        };
        graph.addPass(std::move(canvas));
    }
    return {};
}

Status PipelineGraphBuilder::addShadows() {
    if (ctx.shadowLight == UINT32_MAX) return {};
    shadowImage = graph.createTexture("shadows",
        {cascadeCount * opt.shadowSize, opt.shadowSize, gpu::Format::D32Float, gpu::DepthTarget | gpu::Sampled, "shadow cascades"});
    PassNode node;
    node.name = "shadows";
    node.textures = {{shadowImage, GraphAccess::DepthWrite}};
    node.after = barrierAfter;
    node.run = [this](gpu::CommandList& l) -> Status { return ctx.drawShadows(l, graph.texture(shadowImage)); };
    graph.addPass(std::move(node));
    barrierAfter = {"shadows"};
    return {};
}

void PipelineGraphBuilder::readSceneInputs(PassNode& node, GraphTexture output) {
    if (shadowImage) node.textures.push_back({shadowImage, GraphAccess::Sampled});
    for (auto t : ctx.iblReads) node.textures.push_back({t, GraphAccess::Sampled});
    for (const auto* t : ctx.packed.textures)
        if (const auto image = graph.importTexture(t->texture); image != output)
            node.textures.push_back({image, GraphAccess::Sampled});
    for (const auto* b : ctx.packed.buffers)
        node.buffers.push_back({graph.importBuffer(b->buffer), GraphAccess::BufferRead});
}

Result<std::uint32_t> PipelineGraphBuilder::shadowSlot(GraphTexture image) const {
    if (!image) return noTexture;
    return impl.device->bindless(graph.texture(image));
}

Status PipelineGraphBuilder::addScene(bool needIntermediate, bool split, bool canvasLast) {
    auto add = [&](std::string name, bool opaque, bool transparent) {
        PassNode node;
        node.name = name;
        node.textures = {{currentColor, GraphAccess::ColorWrite}, {depthImage, GraphAccess::DepthWrite}};
        readSceneInputs(node, {});
        node.after = barrierAfter;
        node.run = [this, colour = currentColor, format = currentColorFmt, encode = !needIntermediate && unorm, opaque, transparent,
                    canvasLast](gpu::CommandList& l) -> Status {
            HANIYA_TRY(shadowMap, shadowSlot(shadowImage));
            return ctx.drawScene(l, graph.texture(colour), graph.texture(depthImage), format, encode, opaque, transparent, !canvasLast, shadowMap);
        };
        graph.addPass(std::move(node));
        barrierAfter = {std::move(name)};
    };
    if (!split) {
        add(needIntermediate ? "scene" : "frame", true, true);
        return {};
    }
    add("scene.opaque", true, false);
    if (auto e = emitSlot(PassSlot::AfterOpaque)) return e;
    add("scene.transparent", false, true);
    return {};
}

Status PipelineGraphBuilder::addEffects(const gpu::TextureDesc& sceneDesc, bool lastIsFinal) {
    for (std::size_t k = 0; k < ctx.effects.size(); ++k) {
        const bool last = lastIsFinal && k + 1 == ctx.effects.size();
        const GraphTexture src = currentColor;
        const GraphTexture dst = last ? finalImage : graph.createTexture("effect." + std::to_string(k), sceneDesc);
        const gpu::Format format = last ? ctx.targetDesc.format : sceneDesc.format;
        PassNode node;
        node.name = "effect " + ctx.effects[k];
        node.textures = {{src, GraphAccess::Sampled}, {dst, GraphAccess::ColorWrite}};
        node.after = barrierAfter;
        node.run = [this, k, src, dst, format, encode = last && unorm](gpu::CommandList& l) -> Status {
            HANIYA_TRY(pipe, impl.effectPipeline(ctx.effects[k], format));
            HANIYA_TRY(image, impl.device->bindless(graph.texture(src)));
            l.beginPass({{{graph.texture(dst), std::nullopt}}, std::nullopt});
            l.setPipeline(pipe);
            const EffectConstants ec{image, ctx.linearSamplerSlot, encode, 0,
                                     {1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height)}, {}};
            l.pushConstants(std::as_bytes(std::span(&ec, 1)));
            l.draw(3);
            l.endPass();
            ++ctx.stats.drawCalls; ++ctx.stats.inputTriangles;
            return {};
        };
        barrierAfter = {node.name};
        graph.addPass(std::move(node));
        currentColor = dst;
        currentColorFmt = format;
    }
    return {};
}

Status PipelineGraphBuilder::addPost(bool hasAfterPost) {
    auto present = [&](bool encode) -> Status {
        if (auto e = impl.atm->addBlitPass(graph, *impl.materials, width, height, currentColor, finalImage,
                                           ctx.targetDesc.format, encode, ctx.linearSamplerSlot, barrierAfter, ctx.stats))
            return e;
        currentColor = finalImage;
        currentColorFmt = ctx.targetDesc.format;
        barrierAfter = {"present"};
        return {};
    };
    if (!opt.atmosphere) {
        if (auto e = emitSlot(PassSlot::AfterPost)) return e;
        return currentColor != finalImage ? present(unorm) : Status{};
    }
    HANIYA_TRY(lut, AtmosphereState::resolveLut(*impl.device, *impl.objects, *impl.cache, ctx.frame, opt));
    const auto& passes = opt.pipeline.passes;
    const bool sampled = hasAfterPost && std::any_of(passes.begin(), passes.end(), [&](const auto& p) {
        return p.slot == PassSlot::AfterPost && (readsSceneColor(p) || isLegacyEffect(p));
    });
    // Linear targets keep float precision between tone mapping and AfterPost; UNORM ones get encoded values.
    const gpu::Format format = !sampled ? ctx.targetDesc.format : unorm ? gpu::Format::RGBA8Unorm : gpu::Format::RGBA16Float;
    const GraphTexture toneMapped = sampled
        ? graph.createTexture("postColor", {width, height, format, gpu::RenderTarget | gpu::Sampled, "post color"})
        : finalImage;
    HANIYA_TRY(last, impl.atm->addPostPasses(graph, *impl.materials, width, height, currentColor, toneMapped, format,
                                             unorm, ctx.linearSamplerSlot, *opt.atmosphere, lut, barrierAfter, ctx.stats));
    currentColor = toneMapped;
    currentColorFmt = format;
    barrierAfter = {last};
    if (auto e = emitSlot(PassSlot::AfterPost)) return e;
    return currentColor != finalImage ? present(false) : Status{};
}

Result<std::vector<std::string>> recordPipelineGraph(Renderer::Impl& impl, PipelineRunContext& ctx) {
    if (!impl.customPasses) impl.customPasses = std::make_unique<CustomPassState>(*impl.device);
    if (!impl.atm) impl.atm = std::make_unique<AtmosphereState>(*impl.device);
    PipelineGraphBuilder builder(impl, ctx);
    if (auto e = builder.build()) return *e;
    return ctx.graph->execute(ctx.list, impl.pool);
}

}  // namespace haniya::renderer::detail
