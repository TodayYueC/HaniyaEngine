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
        if (p.renderScene && p.shader.empty() && (p.pixels != render::PixelState{} || p.blend != render::BlendMode::Opaque || !p.outputs.empty()))
            return Error{ErrorCode::InvalidValue, path, "blend, channels, depthCompare, stencil and outputs belong to passes with a shader; in the scene each material has its own"};
        if (p.renderScene && (p.pixels.stencil || p.pixels.depthCompare != render::PixelState{}.depthCompare))
            return Error{ErrorCode::InvalidValue, path, "depthCompare and stencil belong to the materials of the scene"};
        if (p.queue && !p.renderScene)
            return Error{ErrorCode::InvalidValue, path + ".queue", "only a pass with renderScene draws a part of the scene"};
        if (p.attachSceneDepth && !p.depthTarget.empty() && p.depthTarget != "sceneDepth")
            return Error{ErrorCode::InvalidValue, path + ".depthTarget", "attachSceneDepth already names the depth of the scene"};
    }
    return {};
}

}  // namespace

Status PipelineGraphBuilder::build() {
    const bool useAtm = opt.atmosphere.has_value();
    finalImage = graph.importTexture(ctx.target, "final");
    depthImage = graph.importTexture(ctx.depth.texture, "sceneDepth");
    HANIYA_TRY(targets, registerPipelineTargets(graph, opt.pipeline, width, height, ctx.depth.format));
    namedTargets = std::move(targets);
    if (auto e = validatePasses(opt.pipeline, impl.device->dispatchLimits())) return e;
    if (ctx.fogInputs) {
        HANIYA_TRY(reads, packInputs(impl, graph, ctx.frame, opt, opt.atmosphere->fog.inputs, "atmosphere.fog", impl.materials->entries.at(ctx.activeFog), namedTargets));
        fogReads = std::move(reads);
    }

    const auto& passes = opt.pipeline.passes;
    const auto hasSlot = [&](PassSlot slot) {
        return std::any_of(passes.begin(), passes.end(), [&](const auto& p) { return p.slot == slot; });
    };
    const bool scaled = width != ctx.targetDesc.width || height != ctx.targetDesc.height;
    const bool sceneRead = std::ranges::any_of(opt.reads, [](const auto& r) { return r.target == "sceneColor"; });
    const bool needIntermediate = useAtm || sceneRead || !ctx.effects.empty() || opt.antialias.any() || scaled ||
        std::any_of(passes.begin(), passes.end(), [&](const auto& p) {
            // Passes write linear colour, which an UNORM target cannot take without the final encode.
            return readsSceneColor(p) || readsSceneDepth(p) || isLegacyEffect(p) || (unorm && targetsSceneColor(p));
        });
    // The canvas stays on top: once anything runs after the opaque scene, it gets its own last pass.
    const bool canvasLast = needIntermediate ||
        std::any_of(passes.begin(), passes.end(), [](const auto& p) { return p.slot >= PassSlot::AfterOpaque; });

    // Linear colour either way; 8 bits only suffice with sRGB steps.
    const gpu::Format sceneFmt = useAtm && !opt.atmosphere->hdr ? gpu::Format::RGBA8Srgb : gpu::Format::RGBA16Float;
    // Edge blending and resampling work on what is shown, so they need it as a texture.
    displayImage = finalImage;
    if (opt.threeD && (opt.antialias.post || scaled)) {
        displayFormat = unorm ? gpu::Format::RGBA8Unorm : gpu::Format::RGBA16Float;
        displayImage = graph.createTexture("display", {width, height, displayFormat, gpu::RenderTarget | gpu::Sampled, "display colour"});
    }
    const gpu::TextureDesc sceneDesc{width, height, sceneFmt, gpu::RenderTarget | gpu::Sampled, "scene colour"};
    currentColor = needIntermediate ? graph.createTexture("sceneColor", sceneDesc) : displayImage;
    if (needIntermediate) currentColorFmt = sceneFmt;
    if (ctx.hasIbl && ctx.stats.iblRebuilds > 0) barrierAfter = {"ibl"};

    if (auto e = emitSlot(PassSlot::Offscreen)) return e;
    if (auto e = emitSlot(PassSlot::BeforeShadow)) return e;
    if (auto e = addShadows()) return e;
    if (auto e = emitSlot(PassSlot::BeforeOpaque)) return e;
    if (auto e = addScene(needIntermediate, hasSlot(PassSlot::AfterOpaque), canvasLast)) return e;
    if (auto e = emitSlot(PassSlot::AfterTransparent)) return e;
    if (auto e = emitSlot(PassSlot::BeforePost)) return e;
    addReads(true);
    const bool hasAfterPost = hasSlot(PassSlot::AfterPost), temporal = opt.threeD && opt.antialias.temporal;
    if (auto e = addEffects(sceneDesc, !useAtm && !hasAfterPost && !temporal)) return e;
    if (temporal)
        if (auto e = addTemporal(!useAtm && hasAfterPost)) return e;
    if (auto e = addPost(hasAfterPost)) return e;
    if (auto e = addFinish()) return e;
    if (scaled && opt.depthReadback)
        if (auto e = addDepthReadback()) return e;

    if (ctx.hasCanvas && canvasLast) {
        PassNode canvas;
        canvas.name = "canvas";
        canvas.textures = {{finalImage, GraphAccess::ColorWrite}};
        canvas.after = barrierAfter;
        canvas.run = [this](gpu::CommandList& l) -> Status {
            return ctx.drawCanvas(l, graph.texture(finalImage));
        };
        graph.addPass(std::move(canvas));
    }
    addReads(false);
    return {};
}

Status PipelineGraphBuilder::addShadows() {
    if (ctx.cascadeWidth) {
        shadowImage = graph.createTexture("shadows",
            {ctx.cascadeWidth, ctx.cascadeHeight, gpu::Format::D32Float, gpu::DepthTarget | gpu::Sampled, "shadow cascades"});
        PassNode node;
        node.name = "shadows";
        node.textures = {{shadowImage, GraphAccess::DepthWrite}};
        node.after = barrierAfter;
        node.run = [this](gpu::CommandList& l) -> Status { return ctx.drawShadows(l, graph.texture(shadowImage)); };
        graph.addPass(std::move(node));
        barrierAfter = {"shadows"};
    }
    if (!ctx.lampAtlas) return {};
    lampImage = graph.importTexture(ctx.lampAtlas, "lamp shadows");
    if (!shadowImage) shadowImage = lampImage;
    if (!ctx.drawLamps) return {};
    PassNode node;
    node.name = "lamp shadows";
    node.textures = {{lampImage, GraphAccess::DepthWrite}};
    node.after = barrierAfter;
    node.run = [this](gpu::CommandList& l) -> Status { return ctx.drawLamps(l); };
    graph.addPass(std::move(node));
    barrierAfter = {"lamp shadows"};
    return {};
}

void PipelineGraphBuilder::readShadows(PassNode& node) const {
    if (shadowImage) node.textures.push_back({shadowImage, GraphAccess::Sampled});
    if (lampImage && lampImage != shadowImage) node.textures.push_back({lampImage, GraphAccess::Sampled});
}

void PipelineGraphBuilder::readSceneInputs(PassNode& node, GraphTexture output) {
    readShadows(node);
    for (auto t : ctx.iblReads) node.textures.push_back({t, GraphAccess::Sampled});
    for (const auto* t : ctx.packed.textures)
        if (const auto image = graph.importTexture(t->texture); image != output)
            node.textures.push_back({image, GraphAccess::Sampled});
    for (const auto* b : ctx.packed.buffers)
        node.buffers.push_back({graph.importBuffer(b->buffer), GraphAccess::BufferRead});
    for (const PackedPass* reads : std::initializer_list<const PackedPass*>{&fogReads, &ctx.skyReads}) {
        node.textures.insert(node.textures.end(), reads->texAccesses.begin(), reads->texAccesses.end());
        node.buffers.insert(node.buffers.end(), reads->bufAccesses.begin(), reads->bufAccesses.end());
    }
}

Status PipelineGraphBuilder::bindFog() {
    if (!ctx.fogInputs || fogBound) return {};
    HANIYA_TRY(bytes, inputBytes(impl, graph, ctx.frame, opt, opt.atmosphere->fog.inputs, "atmosphere.fog", impl.materials->entries.at(ctx.activeFog), namedTargets));
    fogBound = true;
    if (auto up = impl.device->upload(ctx.fogInputs, bytes); std::holds_alternative<Error>(up)) return std::get<Error>(up);
    return {};
}

Result<std::uint32_t> PipelineGraphBuilder::shadowSlot(GraphTexture image) const {
    if (!image) return noTexture;
    return impl.device->bindless(graph.texture(image));
}

void PipelineGraphBuilder::addBackground() {
    PassNode node;
    node.name = "scene.background";
    node.textures = {{currentColor, GraphAccess::ColorWrite}, {depthImage, GraphAccess::DepthWrite}};
    node.textures.insert(node.textures.end(), ctx.skyReads.texAccesses.begin(), ctx.skyReads.texAccesses.end());
    node.buffers = ctx.skyReads.bufAccesses;
    node.after = barrierAfter;
    // A pass that comes later reads or writes linear colour, so nothing is encoded here.
    node.run = [this, colour = currentColor, format = currentColorFmt](gpu::CommandList& l) -> Status {
        const auto clear = ctx.clearColour(true);
        const SceneDraw draw{.into = {{{graph.texture(colour), clear}}, gpu::DepthAttachment{graph.texture(depthImage), std::nullopt}},
                             .clear = clear, .format = format, .queue = render::SceneQueue::None, .keepDepth = true};
        return ctx.drawScene(l, draw, {});
    };
    graph.addPass(std::move(node));
}

Status PipelineGraphBuilder::addScene(bool needIntermediate, bool split, bool canvasLast) {
    using Queue = render::SceneQueue;
    const auto queue = opt.pipeline.scene;
    const bool opaque = queue == Queue::All || queue == Queue::Opaque, transparent = queue == Queue::All || queue == Queue::Transparent;
    // Passes that draw the opaque part instead leave its depth for what follows.
    const bool depthDrawn = !opaque && std::ranges::any_of(opt.pipeline.passes, [](const auto& p) {
        return p.slot < PassSlot::AfterOpaque && p.kind == PassKind::Graphics && p.depthName() == "sceneDepth" && (p.renderScene || p.depthWrite);
    });
    const auto add = [&](std::string name, Queue part, bool first, bool last) {
        GraphTexture msColour, msDepth;
        // The background alone has no edges to smooth.
        if (part != Queue::None) {
            useSamples(!first || backgroundDrawn, !first || depthDrawn);
            msColour = samples.colour, msDepth = samples.depth;
        }
        PassNode node;
        node.name = name;
        node.textures = {{currentColor, GraphAccess::ColorWrite}, {depthImage, GraphAccess::DepthWrite}};
        if (msColour) {
            node.textures.push_back({msColour, GraphAccess::ColorWrite});
            node.textures.push_back({msDepth, GraphAccess::DepthWrite});
        }
        readSceneInputs(node, {});
        node.after = barrierAfter;
        node.run = [this, colour = currentColor, msColour, msDepth, format = currentColorFmt, encode = !needIntermediate && unorm, part, first,
                    kept = backgroundDrawn, keepDepth = depthDrawn, canvas = last && !canvasLast](gpu::CommandList& l) -> Status {
            if (auto e = bindFog()) return e;
            HANIYA_TRY(shadowMap, shadowSlot(shadowImage));
            const auto clear = ctx.clearColour(!encode);
            const auto cleared = first && !kept ? std::optional(clear) : std::nullopt;
            const auto far = first && !keepDepth ? std::optional(1.0f) : std::nullopt;
            SceneDraw draw{.clear = clear, .format = format, .encode = encode, .shadowMap = shadowMap, .queue = part, .background = !first ? Background::None : kept ? Background::Kept : Background::Draw, .keepDepth = keepDepth, .canvas = canvas};
            if (msColour) {
                draw.samples = ctx.samples;
                draw.into = {{{graph.texture(msColour), cleared, graph.texture(colour)}}, gpu::DepthAttachment{graph.texture(msDepth), far, graph.texture(depthImage)}};
            } else {
                draw.into = {{{graph.texture(colour), cleared}}, gpu::DepthAttachment{graph.texture(depthImage), far}};
            }
            return ctx.drawScene(l, draw, {});
        };
        graph.addPass(std::move(node));
        barrierAfter = {std::move(name)};
        samples.of = msColour ? currentColor : GraphTexture{};
        if (msColour || !depthDrawn) samples.depthStale = !msColour;
    };
    if (!split && !depthDrawn) {
        add(needIntermediate ? "scene" : "frame", queue, true, true);
        return {};
    }
    add("scene.opaque", opaque ? Queue::Opaque : Queue::None, true, !transparent);
    if (auto e = emitSlot(PassSlot::AfterOpaque)) return e;
    if (!transparent) return {};
    add("scene.transparent", Queue::Transparent, false, true);
    return {};
}

Status PipelineGraphBuilder::addEffects(const gpu::TextureDesc& sceneDesc, bool lastIsFinal) {
    for (std::size_t k = 0; k < ctx.effects.size(); ++k) {
        const bool last = lastIsFinal && k + 1 == ctx.effects.size();
        const GraphTexture src = currentColor;
        const GraphTexture dst = last ? displayImage : graph.createTexture("effect." + std::to_string(k), sceneDesc);
        const gpu::Format format = last ? displayFormat : sceneDesc.format;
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
    auto present = [&](Curve curve) -> Status {
        if (auto e = impl.atm->addBlitPass(graph, *impl.materials, currentColor, displayImage, displayFormat,
                                           curve, barrierAfter, ctx.stats))
            return e;
        currentColor = displayImage;
        currentColorFmt = displayFormat;
        barrierAfter = {"present"};
        return {};
    };
    if (!opt.atmosphere) {
        if (auto e = emitSlot(PassSlot::AfterPost)) return e;
        return currentColor != displayImage ? present(unorm ? Curve::Gamma22 : Curve::None) : Status{};
    }
    HANIYA_TRY(lut, AtmosphereState::resolveLut(*impl.device, *impl.objects, *impl.cache, ctx.frame, opt));
    const auto& passes = opt.pipeline.passes;
    // AfterPost passes work on the colour an 8-bit target shows. sRGB hardware takes linear colour and blends it as
    // such, so there every pass that touches the picture goes through a float image. Float targets stay linear.
    const bool shown = isSrgb(ctx.targetDesc.format);
    const bool sampled = hasAfterPost && std::any_of(passes.begin(), passes.end(), [&](const auto& p) {
        return p.slot == PassSlot::AfterPost && (readsSceneColor(p) || isLegacyEffect(p) || (shown && targetsSceneColor(p)));
    });
    const gpu::Format format = !sampled ? displayFormat : unorm ? gpu::Format::RGBA8Unorm : gpu::Format::RGBA16Float;
    const GraphTexture toneMapped = sampled
        ? graph.createTexture("postColor", {width, height, format, gpu::RenderTarget | gpu::Sampled, "post color"})
        : displayImage;
    HANIYA_TRY(last, impl.atm->addPostPasses(graph, *impl.materials, width, height, currentColor, toneMapped, format,
                                             unorm ? Curve::Gamma22 : sampled && shown ? Curve::ToSrgb : Curve::None, ctx.linearSamplerSlot, *opt.atmosphere, lut, barrierAfter, ctx.stats));
    currentColor = toneMapped;
    currentColorFmt = format;
    barrierAfter = {last};
    if (auto e = emitSlot(PassSlot::AfterPost)) return e;
    return currentColor != displayImage ? present(shown ? Curve::FromSrgb : Curve::None) : Status{};
}

Result<std::vector<std::string>> recordPipelineGraph(Renderer::Impl& impl, PipelineRunContext& ctx) {
    if (!impl.customPasses) impl.customPasses = std::make_unique<CustomPassState>(impl.pipes);
    if (!impl.smoothing) impl.smoothing = std::make_unique<SmoothingState>(*impl.device, impl.pipes);
    if (!impl.atm) impl.atm = std::make_unique<AtmosphereState>(*impl.device, impl.pipes);
    PipelineGraphBuilder builder(impl, ctx);
    if (auto e = builder.build()) return *e;
    return ctx.graph->execute(ctx.list, impl.pool);
}

}  // namespace haniya::renderer::detail
