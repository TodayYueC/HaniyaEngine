// Graph nodes of user-declared compute, scene-view and graphics passes.
#include "PipelineGraph.hpp"

#include <algorithm>
#include <cstring>

namespace haniya::renderer::detail {
namespace {
bool readsTarget(const RenderPassDesc& p, std::string_view target) {
    return std::any_of(p.textures.begin(), p.textures.end(), [&](const auto& t) { return t.second.target == target; });
}

// Whether the pass is sure to replace every pixel of its target.
bool replacesTarget(const RenderPassDesc& p, const Materials::Impl::Entry& entry, bool isRaw, bool isEffect) {
    const auto& d = p.draw;
    const bool wholeTriangle = isEffect || (!d.indirectBuffer && d.vertices >= 3 && d.instances && !d.firstVertex);
    return !isRaw && wholeTriangle && p.blend == render::BlendMode::Opaque && p.cull == render::CullMode::None &&
           !(p.attachSceneDepth && p.depthTest) && !entry.shader.find(isEffect ? "effectFragment" : "passFrag")->discards;
}
}  // namespace

bool targetsSceneColor(const RenderPassDesc& p) {
    return p.kind == PassKind::Graphics && !p.outputTexture && (p.outputTarget.empty() || p.outputTarget == "sceneColor");
}

bool PipelineGraphBuilder::isLegacyEffect(const RenderPassDesc& p) const {
    return !impl.materials->entries.contains(p.shader) && impl.materials->effects.contains(p.shader);
}

bool PipelineGraphBuilder::readsSceneColor(const RenderPassDesc& p) const {
    const auto it = impl.materials->entries.find(p.shader);
    return readsTarget(p, "sceneColor") || (it != impl.materials->entries.end() && it->second.readsColor);
}

bool PipelineGraphBuilder::readsSceneDepth(const RenderPassDesc& p) const {
    const auto it = impl.materials->entries.find(p.shader);
    return readsTarget(p, "sceneDepth") || (it != impl.materials->entries.end() && it->second.readsDepth);
}

Status PipelineGraphBuilder::emitSlot(PassSlot slot) {
    std::vector<std::string> emitted;
    for (std::size_t pi = 0; pi < opt.pipeline.passes.size(); ++pi) {
        const auto& p = opt.pipeline.passes[pi];
        if (p.slot != slot) continue;
        PassNode node;
        node.name = p.name;
        node.isGraphics = p.kind == PassKind::Graphics;
        node.after = p.after;
        node.before = p.before;
        for (const auto& prev : barrierAfter)
            if (std::find(node.after.begin(), node.after.end(), prev) == node.after.end())
                node.after.push_back(prev);
        if (auto e = p.kind == PassKind::Compute ? computeNode(p, node)
                   : p.renderScene               ? sceneViewNode(pi, node)
                                                 : graphicsNode(p, node))
            return e;
        graph.addPass(std::move(node));
        emitted.push_back(p.name);
    }
    if (!emitted.empty()) barrierAfter = std::move(emitted);
    return {};
}

Result<PipelineGraphBuilder::Output> PipelineGraphBuilder::outputOf(const RenderPassDesc& p) const {
    const std::string path = "pipeline.pass." + p.name;
    if (p.outputTexture) {
        HANIYA_TRY(obj, resolveResourceTex(impl, ctx.frame, opt, p.outputTexture, path + ".outputTexture"));
        HANIYA_TRY(td, impl.device->describe(obj->texture));
        if (!(td.usage & gpu::RenderTarget))
            return Error{ErrorCode::InvalidValue, path + ".outputTexture", "output texture lacks RenderTarget usage"};
        return Output{graph.importTexture(obj->texture, p.name + ".out"), td.format, td.width, td.height};
    }
    if (targetsSceneColor(p))
        return Output{currentColor, currentColorFmt, width, height};
    const auto it = namedTargets.find(p.outputTarget);
    if (it == namedTargets.end())
        return Error{ErrorCode::MissingInput, path + ".outputTarget", "unknown render target '" + p.outputTarget + "'"};
    const auto& td = graph.textureDesc(it->second);
    return Output{it->second, td.format, td.width, td.height};
}

Status PipelineGraphBuilder::computeNode(const RenderPassDesc& p, PassNode& node) {
    HANIYA_TRY(pipe, impl.customPasses->computePipeline(*impl.materials, p.shader));
    const auto& entry = impl.materials->entries.at(p.shader);
    HANIYA_TRY(packed, packPassBindings(impl, graph, ctx.frame, opt, p, &entry, namedTargets, currentColor, depthImage, false));
    node.textures = std::move(packed.texAccesses);
    node.buffers = std::move(packed.bufAccesses);
    node.run = [this, &p, &entry, pipe, sc = currentColor](gpu::CommandList& l) -> Status {
        HANIYA_TRY(slots, uploadRuntimeBindings(impl, graph, ctx.frame, l, opt, p, entry, namedTargets, sc, depthImage, false));
        l.setPipeline(pipe);
        PassConstants pc{};
        pc.extraBuffer = slots.first;
        pc.sceneColor = pc.sceneDepth = noTexture;
        if (entry.readsColor) { HANIYA_TRY(slot, impl.device->bindless(graph.texture(sc))); pc.sceneColor = slot; }
        if (entry.readsDepth) { HANIYA_TRY(slot, impl.device->bindless(graph.texture(depthImage))); pc.sceneDepth = slot; }
        HANIYA_TRY(sampler, impl.objects->samplerFor(entry.readsDepth ? render::Filter::Nearest : render::Filter::Linear, render::Wrap::Clamp));
        pc.sampler = sampler;
        pc.width = width; pc.height = height;
        pc.frame = ctx.frameBufSlot;
        pc.texelX = 1.0f / static_cast<float>(width);
        pc.texelY = 1.0f / static_cast<float>(height);
        pc.time = opt.time;
        l.pushConstants(std::as_bytes(std::span(&pc, 1)));
        l.dispatch(p.dispatch[0], p.dispatch[1], p.dispatch[2]);
        ++ctx.stats.dispatches;
        return {};
    };
    return {};
}

Status PipelineGraphBuilder::sceneViewNode(std::size_t passIndex, PassNode& node) {
    HANIYA_TRY(out, outputOf(opt.pipeline.passes[passIndex]));
    const GraphTexture offDepth = graph.createTexture(node.name + ".depth",
        {out.width, out.height, gpu::Format::D32Float, gpu::DepthTarget, "offscreen depth"});
    node.textures.push_back({out.texture, GraphAccess::ColorWrite});
    node.textures.push_back({offDepth, GraphAccess::DepthWrite});
    readSceneInputs(node, out.texture);
    // Slots after the shadow pass see its cascades; `shadowImage` is still empty before it.
    const auto msColour = multisampled(node, node.name + ".samples", out.format, gpu::RenderTarget, out.width, out.height);
    const auto msDepth = multisampled(node, node.name + ".depthSamples", gpu::Format::D32Float, gpu::DepthTarget, out.width, out.height);
    node.run = [this, passIndex, out, offDepth, msColour, msDepth, shadows = shadowImage](gpu::CommandList& l) -> Status {
        HANIYA_TRY(shadowMap, shadowSlot(shadows));
        const SceneTargets to = msColour ? SceneTargets{graph.texture(msColour), graph.texture(msDepth), graph.texture(out.texture), {}}
                                         : SceneTargets{graph.texture(out.texture), graph.texture(offDepth), {}, {}};
        return ctx.drawOffscreen(l, passIndex, to, out.format, isUnorm(out.format), shadowMap);
    };
    return {};
}

Status PipelineGraphBuilder::graphicsNode(const RenderPassDesc& p, PassNode& node) {
    const GraphTexture inColor = currentColor;
    HANIYA_TRY(out, outputOf(p));
    const bool pingPong = targetsSceneColor(p) && (readsSceneColor(p) || isLegacyEffect(p));
    if (pingPong) {
        out.texture = graph.createTexture(p.name + ".color",
            {width, height, currentColorFmt, gpu::RenderTarget | gpu::Sampled, "pass pingpong"});
        currentColor = out.texture;
    }

    bool isRaw = false, isEffect = false;
    HANIYA_TRY(pipe, impl.customPasses->graphicsPipeline(*impl.materials, p, out.format, p.attachSceneDepth, isRaw, isEffect));
    const Materials::Impl::Entry* entry = isEffect ? &impl.materials->effects.at(p.shader) : &impl.materials->entries.at(p.shader);
    // The new texture stands for the scene, so it needs the old picture wherever this pass leaves it.
    const bool keepScene = pingPong && !p.clearColor && !replacesTarget(p, *entry, isRaw, isEffect);
    HANIYA_TRY(packed, packPassBindings(impl, graph, ctx.frame, opt, p, entry, namedTargets, inColor, depthImage, isEffect));
    node.textures = std::move(packed.texAccesses);
    node.buffers = std::move(packed.bufAccesses);
    if (isEffect) node.textures.push_back({inColor, GraphAccess::Sampled});
    node.textures.push_back({out.texture, GraphAccess::ColorWrite});
    if (p.attachSceneDepth) node.textures.push_back({depthImage, GraphAccess::DepthWrite});
    node.run = [this, &p, entry, pipe, inColor, out, isRaw, isEffect, keepScene, indirect = packed.indirectBuf](gpu::CommandList& l) -> Status {
        std::optional<std::array<float, 4>> clear;
        if (p.clearColor) clear = {p.clearColor->r, p.clearColor->g, p.clearColor->b, p.clearColor->a};
        else if (graph.undefined(out.texture)) clear = {0, 0, 0, 0};
        std::optional<gpu::DepthAttachment> depth;
        if (p.attachSceneDepth) depth = gpu::DepthAttachment{graph.texture(depthImage), std::nullopt};
        const auto begin = [&]() -> Status {
            l.beginPass({{{graph.texture(out.texture), clear}}, depth});
            if (!keepScene) return {};
            return impl.atm->drawCopy(l, *impl.materials, graph.texture(inColor), out.format, p.attachSceneDepth, Curve::None, ctx.stats);
        };
        const float texelX = 1.0f / static_cast<float>(out.width), texelY = 1.0f / static_cast<float>(out.height);
        if (isEffect) {
            HANIYA_TRY(image, impl.device->bindless(graph.texture(inColor)));
            if (auto e = begin()) return e;
            l.setPipeline(pipe);
            const EffectConstants ec{image, ctx.linearSamplerSlot, 0, 0, {texelX, texelY}, {}};
            l.pushConstants(std::as_bytes(std::span(&ec, 1)));
            l.draw(3);
            l.endPass();
            ++ctx.stats.drawCalls; ++ctx.stats.inputTriangles;
            return {};
        }
        HANIYA_TRY(slots, uploadRuntimeBindings(impl, graph, ctx.frame, l, opt, p, *entry, namedTargets, inColor, depthImage, isRaw));
        if (auto e = begin()) return e;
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
            const bool wantDepth = readsSceneDepth(p);
            PassConstants pc{};
            pc.extraBuffer = slots.first;
            pc.sceneColor = pc.sceneDepth = noTexture;
            if (readsSceneColor(p)) { HANIYA_TRY(slot, impl.device->bindless(graph.texture(inColor))); pc.sceneColor = slot; }
            if (wantDepth) { HANIYA_TRY(slot, impl.device->bindless(graph.texture(depthImage))); pc.sceneDepth = slot; }
            HANIYA_TRY(sampler, impl.objects->samplerFor(wantDepth ? render::Filter::Nearest : render::Filter::Linear, render::Wrap::Clamp));
            pc.sampler = sampler;
            pc.width = out.width; pc.height = out.height;
            pc.frame = ctx.frameBufSlot;
            pc.texelX = texelX; pc.texelY = texelY;
            pc.time = opt.time;
            l.pushConstants(std::as_bytes(std::span(&pc, 1)));
        }
        if (indirect) l.drawIndirect(indirect, p.draw.indirectOffset, p.draw.indirectCount, p.draw.indirectStride);
        else l.draw(p.draw.vertices, p.draw.instances, p.draw.firstVertex, p.draw.firstInstance);
        l.endPass();
        ++ctx.stats.drawCalls;
        ctx.stats.inputTriangles += (p.draw.vertices / 3) * p.draw.instances;
        return {};
    };
    return {};
}

}  // namespace haniya::renderer::detail
