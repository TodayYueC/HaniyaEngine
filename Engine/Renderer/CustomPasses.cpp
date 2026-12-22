// Unified M2-C PassGraph builder: schedules Offscreen, custom Compute/Graphics passes, IBL,
// shadows, scene (with optional opaque/transparent split), legacy effects, bloom, tonemap, and canvas.
#include "CustomPasses.hpp"

#include <algorithm>
#include <cstring>
#include <set>

namespace haniya::renderer::detail {
namespace {

bool readsSceneColor(const RenderPassDesc& p) {
    for (const auto& [k, t] : p.textures)
        if (t.target == "sceneColor") return true;
    return false;
}
bool readsSceneDepth(const RenderPassDesc& p) {
    for (const auto& [k, t] : p.textures)
        if (t.target == "sceneDepth") return true;
    return false;
}
bool targetsSceneColor(const RenderPassDesc& p) {
    return p.kind == PassKind::Graphics && !p.outputTexture &&
           (p.outputTarget.empty() || p.outputTarget == "sceneColor");
}

}  // namespace

Result<std::vector<std::string>> recordPipelineGraph(Renderer::Impl& impl, PipelineRunContext& ctx) {
    if (!impl.customPasses) impl.customPasses = std::make_unique<CustomPassState>(*impl.device);
    if (!impl.atm) impl.atm = std::make_unique<AtmosphereState>(*impl.device);

    const auto& opt = ctx.options;
    const std::uint32_t width = ctx.targetDesc.width, height = ctx.targetDesc.height;
    const bool unorm = ctx.targetDesc.format == gpu::Format::RGBA8Unorm || ctx.targetDesc.format == gpu::Format::BGRA8Unorm;
    const bool useAtm = opt.atmosphere.has_value();
    const bool useHdr = useAtm ? opt.atmosphere->hdr : !ctx.effects.empty();

    ResolvedLut lut{};
    if (useAtm) {
        HANIYA_TRY(resolvedLut, AtmosphereState::resolveLut(*impl.device, *impl.objects, *impl.cache, ctx.frame, opt));
        lut = resolvedLut;
    }

    PassGraph& graph = *ctx.graph;
    const GraphTexture finalImage = graph.importTexture(ctx.target, "final");
    const GraphTexture depthImage = graph.importTexture(impl.depth, "sceneDepth");

    // 1. Validate & register named transient targets.
    HANIYA_TRY(namedTargets, registerPipelineTargets(graph, opt.pipeline, width, height));

    // Check pass names & dispatch limits up front.
    auto isLegacyEffect = [&](const RenderPassDesc& p) {
        return !impl.materials->entries.contains(p.shader) && impl.materials->effects.contains(p.shader);
    };
    const auto dLimits = impl.device->dispatchLimits();
    std::set<std::string> passNames;
    bool hasAfterOpaque = false, hasAfterPost = false, hasLatePass = false, needIntermediate = useAtm || !ctx.effects.empty();
    for (const auto& p : opt.pipeline.passes) {
        const std::string ppath = "pipeline.pass." + p.name;
        if (p.name.empty()) return Error{ErrorCode::InvalidValue, "pipeline.pass", "pass name cannot be empty"};
        if (!passNames.insert(p.name).second)
            return Error{ErrorCode::Conflict, ppath, "duplicate pass name '" + p.name + "'"};
        if (p.kind == PassKind::Compute) {
            if (p.dispatch[0] == 0 || p.dispatch[1] == 0 || p.dispatch[2] == 0 ||
                p.dispatch[0] > dLimits[0] || p.dispatch[1] > dLimits[1] || p.dispatch[2] > dLimits[2])
                return Error{ErrorCode::OutOfRange, ppath + ".dispatch", "dispatch dimensions out of range"};
        }
        if (p.slot == PassSlot::AfterOpaque) hasAfterOpaque = true;
        if (p.slot == PassSlot::AfterPost) hasAfterPost = true;
        if (p.slot >= PassSlot::AfterOpaque) hasLatePass = true;
        if (readsSceneColor(p) || readsSceneDepth(p) || isLegacyEffect(p)) needIntermediate = true;
    }

    // The canvas stays on top: once anything runs after the opaque scene, it gets its own last pass.
    const bool canvasLast = needIntermediate || hasLatePass;

    const gpu::Format sceneFmt = useHdr ? gpu::Format::RGBA16Float
                               : (useAtm ? gpu::Format::RGBA8Unorm : gpu::Format::RGBA16Float);
    const gpu::TextureDesc hdrDesc{width, height, sceneFmt, gpu::RenderTarget | gpu::Sampled, "scene colour"};
    GraphTexture currentColor = needIntermediate ? graph.createTexture("sceneColor", hdrDesc) : finalImage;
    gpu::Format currentColorFmt = needIntermediate ? sceneFmt : ctx.targetDesc.format;

    std::vector<std::string> barrierAfter;
    if (ctx.hasIbl && ctx.stats.iblRebuilds > 0)
        barrierAfter.push_back("ibl");

    auto emitSlotPasses = [&](PassSlot slot) -> Status {
        std::vector<std::string> emitted;
        for (std::size_t pi = 0; pi < opt.pipeline.passes.size(); ++pi) {
            const auto& p = opt.pipeline.passes[pi];
            if (p.slot != slot) continue;
            const std::string ppath = "pipeline.pass." + p.name;
            PassNode node;
            node.name = p.name;
            node.isGraphics = (p.kind == PassKind::Graphics);
            node.after = p.after;
            node.before = p.before;
            for (const auto& prev : barrierAfter)
                if (std::find(node.after.begin(), node.after.end(), prev) == node.after.end())
                    node.after.push_back(prev);

            if (p.kind == PassKind::Compute) {
                HANIYA_TRY(pipe, impl.customPasses->computePipeline(*impl.materials, p.shader));
                const auto& entry = impl.materials->entries.at(p.shader);
                HANIYA_TRY(packed, packPassBindings(impl, graph, ctx.frame, ctx.list, opt, p, &entry, namedTargets,
                                                    currentColor, depthImage, false, false));
                node.textures = std::move(packed.texAccesses);
                node.buffers = std::move(packed.bufAccesses);
                const GraphTexture sc = currentColor;
                node.run = [&impl, &graph, &ctx, &p, &entry, pipe, namedTargets, sc, depthImage, width, height](gpu::CommandList& l) -> Status {
                    HANIYA_TRY(slots, uploadRuntimeBindings(impl, graph, ctx.frame, l, ctx.options, p, entry, namedTargets, sc, depthImage, false));
                    l.setPipeline(pipe);
                    PassConstants pc{};
                    pc.extraBuffer = slots.first;
                    pc.sceneColor = noTexture;
                    pc.sceneDepth = noTexture;
                    pc.sampler = ctx.linearSamplerSlot;
                    pc.width = width; pc.height = height;
                    pc.frame = ctx.frameBufSlot;
                    pc.texelX = 1.0f / static_cast<float>(width);
                    pc.texelY = 1.0f / static_cast<float>(height);
                    pc.time = ctx.options.time;
                    l.pushConstants(std::as_bytes(std::span(&pc, 1)));
                    l.dispatch(p.dispatch[0], p.dispatch[1], p.dispatch[2]);
                    ++ctx.stats.dispatches;
                    return {};
                };
            } else if (p.renderScene) {
                HANIYA_TRY(ext, offscreenPassExtent(impl, ctx.frame, opt, p, width, height));
                GraphTexture outTex{};
                gpu::Format outFmt = gpu::Format::RGBA8Unorm;
                if (p.outputTexture) {
                    HANIYA_TRY(obj, resolveResourceTex(impl, ctx.frame, opt, p.outputTexture, ppath + ".outputTexture"));
                    HANIYA_TRY(td, impl.device->describe(obj->texture));
                    if (!(td.usage & gpu::RenderTarget))
                        return Error{ErrorCode::InvalidValue, ppath + ".outputTexture", "output texture lacks RenderTarget usage"};
                    outTex = graph.importTexture(obj->texture, p.name + ".out");
                    outFmt = td.format;
                } else if (!p.outputTarget.empty() && p.outputTarget != "sceneColor") {
                    outTex = namedTargets.at(p.outputTarget);
                    outFmt = graph.textureDesc(outTex).format;
                } else {
                    outTex = currentColor;
                    outFmt = currentColorFmt;
                }
                const GraphTexture offDepth = graph.createTexture(p.name + ".depth",
                    {ext.first, ext.second, gpu::Format::D32Float, gpu::DepthTarget, "offscreen depth"});
                node.textures.push_back({outTex, GraphAccess::ColorWrite});
                node.textures.push_back({offDepth, GraphAccess::DepthWrite});
                for (const auto* t : ctx.packed.textures)
                    if (t->texture.index != graph.texture(outTex).index || t->texture.generation != graph.texture(outTex).generation)
                        node.textures.push_back({graph.importTexture(t->texture), GraphAccess::Sampled});
                const bool enc = (outFmt == gpu::Format::RGBA8Unorm || outFmt == gpu::Format::BGRA8Unorm);
                node.run = [&ctx, &graph, pi, outTex, offDepth, outFmt, enc](gpu::CommandList& l) -> Status {
                    return ctx.drawOffscreen(l, pi, graph.texture(outTex), graph.texture(offDepth), outFmt, enc, noTexture);
                };
            } else {
                // Custom GraphicsPass (Pass / Raw / Effect).
                const bool toScene = targetsSceneColor(p);
                const bool pingPong = toScene && (readsSceneColor(p) || isLegacyEffect(p));
                GraphTexture inColor = currentColor;
                GraphTexture outTex{};
                gpu::Format outFmt = currentColorFmt;
                std::uint32_t outW = width, outH = height;
                if (p.outputTexture) {
                    HANIYA_TRY(obj, resolveResourceTex(impl, ctx.frame, opt, p.outputTexture, ppath + ".outputTexture"));
                    HANIYA_TRY(td, impl.device->describe(obj->texture));
                    if (!(td.usage & gpu::RenderTarget))
                        return Error{ErrorCode::InvalidValue, ppath + ".outputTexture", "output texture lacks RenderTarget usage"};
                    outTex = graph.importTexture(obj->texture, p.name + ".out");
                    outFmt = td.format; outW = td.width; outH = td.height;
                } else if (!p.outputTarget.empty() && p.outputTarget != "sceneColor") {
                    const auto it = namedTargets.find(p.outputTarget);
                    if (it == namedTargets.end())
                        return Error{ErrorCode::MissingInput, ppath + ".outputTarget", "unknown render target '" + p.outputTarget + "'"};
                    outTex = it->second;
                    const auto& gd = graph.textureDesc(outTex);
                    outFmt = gd.format; outW = gd.width; outH = gd.height;
                } else if (pingPong) {
                    const gpu::TextureDesc nextDesc{width, height, currentColorFmt, gpu::RenderTarget | gpu::Sampled, "pass pingpong"};
                    outTex = graph.createTexture(p.name + ".color", nextDesc);
                    currentColor = outTex;
                } else {
                    outTex = currentColor;
                }

                bool isRaw = false, isEffect = false;
                HANIYA_TRY(pipe, impl.customPasses->graphicsPipeline(*impl.materials, p, outFmt, p.attachSceneDepth, isRaw, isEffect));
                const Materials::Impl::Entry* entry = isEffect ? &impl.materials->effects.at(p.shader) : &impl.materials->entries.at(p.shader);
                HANIYA_TRY(packed, packPassBindings(impl, graph, ctx.frame, ctx.list, opt, p, entry, namedTargets,
                                                    inColor, depthImage, isRaw, isEffect));
                node.textures = std::move(packed.texAccesses);
                node.buffers = std::move(packed.bufAccesses);
                if (isEffect) node.textures.push_back({inColor, GraphAccess::Sampled});
                node.textures.push_back({outTex, GraphAccess::ColorWrite});
                if (p.attachSceneDepth) node.textures.push_back({depthImage, GraphAccess::DepthWrite});
                const gpu::BufferHandle indBuf = packed.indirectBuf;
                const bool wantSceneColor = readsSceneColor(p) || isEffect;
                const bool wantSceneDepth = readsSceneDepth(p);
                node.run = [&impl, &graph, &ctx, &p, entry, pipe, namedTargets, inColor, outTex, depthImage,
                            isRaw, isEffect, indBuf, wantSceneColor, wantSceneDepth, outW, outH](gpu::CommandList& l) -> Status {
                    std::optional<std::array<float, 4>> clear;
                    if (p.clearColor) clear = {p.clearColor->r, p.clearColor->g, p.clearColor->b, p.clearColor->a};
                    std::optional<gpu::DepthAttachment> depthAtt;
                    if (p.attachSceneDepth) depthAtt = gpu::DepthAttachment{graph.texture(depthImage), std::nullopt};
                    if (isEffect) {
                        HANIYA_TRY(imgSlot, impl.device->bindless(graph.texture(inColor)));
                        l.beginPass({{{graph.texture(outTex), clear}}, depthAtt});
                        l.setPipeline(pipe);
                        const EffectConstants ec{imgSlot, ctx.linearSamplerSlot, 0, 0,
                                                 {1.0f / static_cast<float>(outW), 1.0f / static_cast<float>(outH)}, {}};
                        l.pushConstants(std::as_bytes(std::span(&ec, 1)));
                        l.draw(3);
                        l.endPass();
                        ++ctx.stats.drawCalls; ++ctx.stats.inputTriangles;
                        return {};
                    }
                    HANIYA_TRY(slots, uploadRuntimeBindings(impl, graph, ctx.frame, l, ctx.options, p, *entry,
                                                            namedTargets, inColor, depthImage, isRaw));
                    l.beginPass({{{graph.texture(outTex), clear}}, depthAtt});
                    l.setPipeline(pipe);
                    if (isRaw) {
                        Constants c{};
                        if (ctx.mainView) {
                            std::memcpy(c.view, ctx.mainView->rows, sizeof c.view);
                            c.eye[0] = ctx.mainView->eye.x; c.eye[1] = ctx.mainView->eye.y; c.eye[2] = ctx.mainView->eye.z;
                        } else {
                            c.view[0][0] = c.view[1][1] = c.view[2][2] = c.view[3][3] = 1.0f;
                        }
                        c.frame = ctx.frameBufSlot;
                        c.materials = slots.second;
                        l.pushConstants(std::as_bytes(std::span(&c, 1)));
                    } else {
                        PassConstants pc{};
                        pc.extraBuffer = slots.first;
                        if (wantSceneColor) { HANIYA_TRY(cs, impl.device->bindless(graph.texture(inColor))); pc.sceneColor = cs; }
                        else pc.sceneColor = noTexture;
                        if (wantSceneDepth) { HANIYA_TRY(ds, impl.device->bindless(graph.texture(depthImage))); pc.sceneDepth = ds; }
                        else pc.sceneDepth = noTexture;
                        HANIYA_TRY(smp, impl.objects->samplerFor(wantSceneDepth ? render::Filter::Nearest : render::Filter::Linear, render::Wrap::Clamp));
                        pc.sampler = smp;
                        pc.width = outW; pc.height = outH;
                        pc.frame = ctx.frameBufSlot;
                        pc.texelX = 1.0f / static_cast<float>(outW);
                        pc.texelY = 1.0f / static_cast<float>(outH);
                        pc.time = ctx.options.time;
                        l.pushConstants(std::as_bytes(std::span(&pc, 1)));
                    }
                    if (indBuf) l.drawIndirect(indBuf, p.draw.indirectOffset, p.draw.indirectCount, p.draw.indirectStride);
                    else l.draw(p.draw.vertices, p.draw.instances, p.draw.firstVertex, p.draw.firstInstance);
                    l.endPass();
                    ++ctx.stats.drawCalls;
                    ctx.stats.inputTriangles += (p.draw.vertices / 3) * p.draw.instances;
                    return {};
                };
            }
            graph.addPass(std::move(node));
            emitted.push_back(p.name);
        }
        if (!emitted.empty()) barrierAfter = std::move(emitted);
        return {};
    };

    if (auto e = emitSlotPasses(PassSlot::Offscreen)) return *e;
    if (auto e = emitSlotPasses(PassSlot::BeforeShadow)) return *e;

    GraphTexture shadowImage{};
    if (ctx.shadowLight != UINT32_MAX) {
        shadowImage = graph.createTexture("shadows",
            {cascadeCount * opt.shadowSize, opt.shadowSize, gpu::Format::D32Float, gpu::DepthTarget | gpu::Sampled, "shadow cascades"});
        PassNode sh;
        sh.name = "shadows";
        sh.textures = {{shadowImage, GraphAccess::DepthWrite}};
        sh.after = barrierAfter;
        sh.run = [&ctx, &graph, shadowImage](gpu::CommandList& l) -> Status { return ctx.drawShadows(l, graph.texture(shadowImage)); };
        graph.addPass(std::move(sh));
        barrierAfter = {"shadows"};
    }

    if (auto e = emitSlotPasses(PassSlot::BeforeOpaque)) return *e;

    // Scene pass(es).
    std::vector<std::pair<GraphTexture, GraphAccess>> sceneReads;
    if (shadowImage) sceneReads.push_back({shadowImage, GraphAccess::Sampled});
    for (auto t : ctx.iblReads) sceneReads.push_back({t, GraphAccess::Sampled});
    for (const auto* t : ctx.packed.textures)
        sceneReads.push_back({graph.importTexture(t->texture), GraphAccess::Sampled});
    std::vector<std::pair<GraphBuffer, GraphAccess>> sceneBufs;
    for (const auto* b : ctx.packed.buffers)
        sceneBufs.push_back({graph.importBuffer(b->buffer), GraphAccess::BufferRead});

    const bool sceneEnc = !needIntermediate && unorm;
    auto makeSceneNode = [&](std::string name, bool doOpaque, bool doTrans) {
        PassNode node;
        node.name = std::move(name);
        node.textures = sceneReads;
        node.textures.push_back({currentColor, GraphAccess::ColorWrite});
        node.textures.push_back({depthImage, GraphAccess::DepthWrite});
        node.buffers = sceneBufs;
        node.after = barrierAfter;
        const GraphTexture sc = currentColor;
        node.run = [&impl, &ctx, &graph, sc, depthImage, shadowImage, currentColorFmt, sceneEnc, doOpaque, doTrans, canvasLast](gpu::CommandList& l) -> Status {
            std::uint32_t sm = noTexture;
            if (shadowImage) { HANIYA_TRY(s, impl.device->bindless(graph.texture(shadowImage))); sm = s; }
            return ctx.drawScene(l, graph.texture(sc), graph.texture(depthImage), currentColorFmt, sceneEnc, doOpaque, doTrans, !canvasLast, sm);
        };
        const std::string outName = node.name;
        graph.addPass(std::move(node));
        barrierAfter = {outName};
    };
    if (hasAfterOpaque) {
        makeSceneNode("scene.opaque", true, false);
        if (auto e = emitSlotPasses(PassSlot::AfterOpaque)) return *e;
        makeSceneNode("scene.transparent", false, true);
    } else {
        makeSceneNode(needIntermediate ? "scene" : "frame", true, true);
    }

    if (auto e = emitSlotPasses(PassSlot::AfterTransparent)) return *e;
    if (auto e = emitSlotPasses(PassSlot::BeforePost)) return *e;

    // Legacy effects (if any).
    for (std::size_t k = 0; k < ctx.effects.size(); ++k) {
        const bool lastEff = (k + 1 == ctx.effects.size()) && !useAtm && !hasAfterPost;
        const GraphTexture src = currentColor;
        const GraphTexture dst = lastEff ? finalImage : graph.createTexture("effect." + std::to_string(k), hdrDesc);
        const gpu::Format dstFmt = lastEff ? ctx.targetDesc.format : hdrDesc.format;
        const std::string ename = "effect " + ctx.effects[k];
        PassNode ef;
        ef.name = ename;
        ef.textures = {{src, GraphAccess::Sampled}, {dst, GraphAccess::ColorWrite}};
        ef.after = barrierAfter;
        ef.run = [&impl, &ctx, &graph, name = ctx.effects[k], src, dst, dstFmt, lastEff, unorm, width, height](gpu::CommandList& l) -> Status {
            HANIYA_TRY(pipe, impl.effectPipeline(name, dstFmt));
            HANIYA_TRY(img, impl.device->bindless(graph.texture(src)));
            l.beginPass({{{graph.texture(dst), std::nullopt}}, std::nullopt});
            l.setPipeline(pipe);
            const EffectConstants ec{img, ctx.linearSamplerSlot, lastEff && unorm, 0,
                                     {1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height)}, {}};
            l.pushConstants(std::as_bytes(std::span(&ec, 1)));
            l.draw(3);
            l.endPass();
            ++ctx.stats.drawCalls; ++ctx.stats.inputTriangles;
            return {};
        };
        graph.addPass(std::move(ef));
        currentColor = dst;
        currentColorFmt = dstFmt;
        barrierAfter = {ename};
    }

    if (useAtm) {
        const bool postNeedsSample = hasAfterPost && std::any_of(opt.pipeline.passes.begin(), opt.pipeline.passes.end(),
            [&](const RenderPassDesc& p) { return p.slot == PassSlot::AfterPost && (readsSceneColor(p) || isLegacyEffect(p)); });
        // Linear targets keep float precision between tone mapping and AfterPost; UNORM ones get encoded values.
        const gpu::Format tmFmt = !postNeedsSample ? ctx.targetDesc.format
                                : unorm            ? gpu::Format::RGBA8Unorm
                                                   : gpu::Format::RGBA16Float;
        const GraphTexture tmDst = postNeedsSample
            ? graph.createTexture("postColor", {width, height, tmFmt, gpu::RenderTarget | gpu::Sampled, "post color"})
            : finalImage;
        HANIYA_TRY(tmName, impl.atm->addPostPasses(graph, *impl.materials, width, height, currentColor, tmDst, tmFmt,
                                                   unorm, ctx.linearSamplerSlot, *opt.atmosphere, lut, barrierAfter, ctx.stats));
        currentColor = tmDst;
        currentColorFmt = tmFmt;
        barrierAfter = {tmName};
    } else if (currentColor.id != finalImage.id && !hasAfterPost) {
        if (auto e = impl.atm->addBlitPass(graph, *impl.materials, width, height, currentColor, finalImage,
                                           ctx.targetDesc.format, unorm, ctx.linearSamplerSlot, barrierAfter, ctx.stats))
            return *e;
        currentColor = finalImage;
        currentColorFmt = ctx.targetDesc.format;
        barrierAfter = {"present"};
    }

    if (auto e = emitSlotPasses(PassSlot::AfterPost)) return *e;

    if (currentColor.id != finalImage.id) {
        if (auto e = impl.atm->addBlitPass(graph, *impl.materials, width, height, currentColor, finalImage,
                                           ctx.targetDesc.format, !useAtm && unorm, ctx.linearSamplerSlot, barrierAfter, ctx.stats))
            return *e;
        barrierAfter = {"present"};
    }

    if (ctx.hasCanvas && canvasLast) {
        PassNode cv;
        cv.name = "canvas";
        cv.textures = {{finalImage, GraphAccess::ColorWrite}, {depthImage, GraphAccess::DepthWrite}};
        cv.after = barrierAfter;
        cv.run = [&ctx, &graph, finalImage, depthImage](gpu::CommandList& l) -> Status {
            return ctx.drawCanvas(l, graph.texture(finalImage), graph.texture(depthImage));
        };
        graph.addPass(std::move(cv));
    }

    return graph.execute(ctx.list, impl.pool);
}

}  // namespace haniya::renderer::detail
