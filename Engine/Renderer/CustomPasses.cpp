// Graph nodes of user-declared compute, scene-view and graphics passes.
#include "PipelineGraph.hpp"

#include <algorithm>
#include <bit>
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
    const auto plain = mapColorState(render::BlendMode::Opaque, {}, render::allChannels);
    const bool everywhere = p.depthName().empty() || (!p.depthTest && !p.pixels.stencil);
    return !isRaw && wholeTriangle && entry.outputs.empty() && mapColorState(p.blend, p.pixels.blend, p.pixels.channels) == plain &&
           p.cull == render::CullMode::None && everywhere && !entry.shader.find(isEffect ? "effectFragment" : "passFrag")->discards;
}
}  // namespace

bool targetsSceneColor(const RenderPassDesc& p) {
    if (!p.outputs.empty()) return std::ranges::any_of(p.outputs, [](const auto& o) { return o.second.target == "sceneColor"; });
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

Result<PipelineGraphBuilder::Output> PipelineGraphBuilder::outputOf(const render::PassOutput& o, const std::string& path) const {
    Output out;
    if (o.texture && !o.target.empty()) return Error{ErrorCode::InvalidValue, path, "specify either target or texture handle, not both"};
    if (o.texture) {
        HANIYA_TRY(obj, resolveResourceTex(impl, ctx.frame, opt, o.texture, path));
        HANIYA_TRY(td, impl.device->describe(obj->texture));
        if (!(td.usage & gpu::RenderTarget))
            return Error{ErrorCode::InvalidValue, path, "output texture lacks RenderTarget usage"};
        if (o.mip >= td.mips || o.layer >= td.layers)
            return Error{ErrorCode::OutOfRange, path, "level " + std::to_string(o.mip) + " and layer " + std::to_string(o.layer) + " of a texture that has " +
                                                          std::to_string(td.mips) + " and " + std::to_string(td.layers)};
        out = {graph.importTexture(obj->texture, path), td.format, std::max(1u, td.width >> o.mip), std::max(1u, td.height >> o.mip), o.mip, o.layer, {}, {}};
    } else if (o.target.empty() || o.target == "sceneColor") {
        out = {currentColor, currentColorFmt, width, height, 0, 0, {}, {}};
    } else {
        const auto it = namedTargets.find(o.target);
        if (it == namedTargets.end())
            return Error{ErrorCode::MissingInput, path, "unknown render target '" + o.target + "'"};
        const auto& td = graph.textureDesc(it->second);
        if (gpu::isDepth(td.format)) return Error{ErrorCode::InvalidValue, path, "'" + o.target + "' holds depth; name it as depthTarget"};
        out = {it->second, td.format, td.width, td.height, 0, 0, {}, {}};
    }
    out.state = mapColorState(o.blend, o.blendState, o.channels);
    out.clear = o.clearColor;
    return out;
}

Result<PipelineGraphBuilder::Output> PipelineGraphBuilder::outputOf(const RenderPassDesc& p) const {
    const auto path = "pipeline.pass." + p.name + (p.outputTexture ? ".outputTexture" : ".outputTarget");
    return outputOf({p.outputTarget, p.outputTexture, p.outputMip, p.outputLayer, p.clearColor, p.blend, p.pixels.blend, p.pixels.channels}, path);
}

Result<std::vector<PipelineGraphBuilder::Output>> PipelineGraphBuilder::outputsOf(const RenderPassDesc& p, const Materials::Impl::Entry& entry) const {
    const std::string path = "pipeline.pass." + p.name + ".outputs";
    static constexpr const char* words[]{"floating numbers", "int", "uint"};
    std::vector<Output> out;
    const auto add = [&](Output o, gpu::Numbers writes, const std::string& where) -> Status {
        if (const auto has = gpu::numbersOf(o.format); has != writes)
            return Error{ErrorCode::InvalidValue, where, std::string("the shader writes ") + words[int(writes)] + " and the target holds " + words[int(has)] +
                                                             (entry.outputs.empty() ? "; declare it in the shader, such as outputs: { id: \"uint\" }" : "")};
        if (!out.empty() && (o.width != out[0].width || o.height != out[0].height))
            return Error{ErrorCode::InvalidValue, where, "all outputs of a pass have one size; this one is " + std::to_string(o.width) + "x" + std::to_string(o.height) +
                                                             ", the first is " + std::to_string(out[0].width) + "x" + std::to_string(out[0].height)};
        out.push_back(std::move(o));
        return {};
    };
    if (entry.outputs.empty()) {
        if (!p.outputs.empty()) return Error{ErrorCode::InvalidValue, path, "shader '" + p.shader + "' declares no outputs"};
        HANIYA_TRY(one, outputOf(p));
        if (auto e = add(std::move(one), gpu::Numbers::Float, "pipeline.pass." + p.name)) return *e;
        return out;
    }
    for (const auto& [name, to] : p.outputs)
        if (std::ranges::none_of(entry.outputs, [&](const auto& o) { return o.name == name; }))
            return Error{ErrorCode::InvalidValue, path + "." + name, "shader '" + p.shader + "' declares no output of this name"};
    for (const auto& [name, type] : entry.outputs) {
        const auto it = p.outputs.find(name);
        if (it == p.outputs.end()) return Error{ErrorCode::MissingInput, path + "." + name, "say where this output goes: a target or a texture"};
        HANIYA_TRY(one, outputOf(it->second, path + "." + name));
        using U = render::UniformType;
        const auto writes = type == U::Int || type == U::IVec2 || type == U::IVec4 ? gpu::Numbers::Int : type == U::Uint || type == U::UVec2 || type == U::UVec4 ? gpu::Numbers::Uint : gpu::Numbers::Float;
        if (auto e = add(std::move(one), writes, path + "." + name)) return *e;
    }
    return out;
}

Result<GraphTexture> PipelineGraphBuilder::depthOf(const RenderPassDesc& p, const Output& beside) const {
    const std::string name(p.depthName()), path = "pipeline.pass." + p.name + ".depthTarget";
    if (name.empty()) {
        if (p.pixels.stencil) return Error{ErrorCode::InvalidValue, "pipeline.pass." + p.name + ".stencil", "the stencil lies with the depth; name a depthTarget"};
        return GraphTexture{};
    }
    auto image = depthImage;
    auto w = width, h = height;
    if (name != "sceneDepth") {
        const auto it = namedTargets.find(name);
        if (it == namedTargets.end()) return Error{ErrorCode::MissingInput, path, "unknown render target '" + name + "'"};
        const auto& td = graph.textureDesc(image = it->second);
        if (!gpu::isDepth(td.format)) return Error{ErrorCode::InvalidValue, path, "'" + name + "' is not a d32f target"};
        w = td.width, h = td.height;
    }
    if (w != beside.width || h != beside.height)
        return Error{ErrorCode::InvalidValue, path, "'" + name + "' is " + std::to_string(w) + "x" + std::to_string(h) + " and the pass draws " + std::to_string(beside.width) + "x" + std::to_string(beside.height)};
    return image;
}

std::optional<std::array<float, 4>> PipelineGraphBuilder::clearOf(const Output& out) const {
    if (!out.clear) return graph.undefined(out.texture) ? std::optional(std::array<float, 4>{}) : std::nullopt;
    const std::array<float, 4> c{out.clear->r, out.clear->g, out.clear->b, out.clear->a};
    const auto numbers = gpu::numbersOf(out.format);
    if (numbers == gpu::Numbers::Float) return c;
    // The same words, as whole numbers.
    std::array<float, 4> bits{};
    for (int i = 0; i < 4; ++i)
        bits[i] = numbers == gpu::Numbers::Int ? std::bit_cast<float>(std::int32_t(c[i])) : std::bit_cast<float>(std::uint32_t(c[i]));
    return bits;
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
    const auto& p = opt.pipeline.passes[passIndex];
    HANIYA_TRY(out, outputOf(p));
    if (gpu::isInteger(out.format)) return Error{ErrorCode::InvalidValue, "pipeline.pass." + p.name, "the scene is drawn as colours, which a target of whole numbers cannot take"};
    HANIYA_TRY(named, depthOf(p, out));
    const GraphTexture depth = named ? named : graph.createTexture(node.name + ".depth",
        {out.width, out.height, ctx.depth.format, gpu::DepthTarget, "offscreen depth"});
    node.textures.push_back({out.texture, GraphAccess::ColorWrite});
    node.textures.push_back({depth, GraphAccess::DepthWrite});
    readSceneInputs(node, out.texture);
    // Depth that stays has no samples, so such a pass is drawn without them.
    const bool keepDepth = named && p.clearDepth == false;
    // Slots after the shadow pass see its cascades; `shadowImage` is still empty before it.
    const auto msColour = keepDepth ? GraphTexture{} : multisampled(node, node.name + ".samples", out.format, gpu::RenderTarget, out.width, out.height);
    const auto msDepth = keepDepth ? GraphTexture{} : multisampled(node, node.name + ".depthSamples", ctx.depth.format, gpu::DepthTarget, out.width, out.height);
    node.run = [this, passIndex, out, depth, keepDepth, named = bool(named), msColour, msDepth, shadows = shadowImage](gpu::CommandList& l) -> Status {
        HANIYA_TRY(shadowMap, shadowSlot(shadows));
        const SceneTargets to = msColour ? SceneTargets{graph.texture(msColour), graph.texture(msDepth), graph.texture(out.texture), named ? graph.texture(depth) : gpu::TextureHandle{}, out.mip, out.layer}
                                         : SceneTargets{graph.texture(out.texture), graph.texture(depth), {}, {}, out.mip, out.layer};
        return ctx.drawOffscreen(l, passIndex, to, out.format, isUnorm(out.format), shadowMap, keepDepth && !graph.undefined(depth));
    };
    return {};
}

Status PipelineGraphBuilder::graphicsNode(const RenderPassDesc& p, PassNode& node) {
    const GraphTexture inColor = currentColor;
    HANIYA_TRY(shader, CustomPassState::graphicsShader(*impl.materials, p.shader));
    const auto* entry = shader.entry;
    const bool isRaw = shader.raw, isEffect = shader.effect;
    HANIYA_TRY(outs, outputsOf(p, *entry));
    HANIYA_TRY(depth, depthOf(p, outs[0]));
    // The new texture stands for the scene, so it needs the old picture wherever this pass leaves it.
    bool keepScene = false;
    Output scene;
    if (readsSceneColor(p) || isEffect)
        for (auto& out : outs)
            if (out.texture == inColor) {
                keepScene = !out.clear && !replacesTarget(p, *entry, isRaw, isEffect);
                currentColor = out.texture = graph.createTexture(p.name + ".color",
                    {width, height, currentColorFmt, gpu::RenderTarget | gpu::Sampled, "pass pingpong"});
                scene = out;
            }
    std::vector<gpu::Format> formats;
    std::vector<gpu::ColorState> states;
    for (const auto& out : outs) formats.push_back(out.format), states.push_back(out.state);
    HANIYA_TRY(pipe, impl.customPasses->graphicsPipeline(*impl.materials, p, std::move(formats), std::move(states), depth ? std::optional(ctx.depth.format) : std::nullopt));
    HANIYA_TRY(packed, packPassBindings(impl, graph, ctx.frame, opt, p, entry, namedTargets, inColor, depthImage, isEffect));
    node.textures = std::move(packed.texAccesses);
    node.buffers = std::move(packed.bufAccesses);
    if (isEffect) node.textures.push_back({inColor, GraphAccess::Sampled});
    // Several levels or layers of one texture are one use of it; the same one twice stays a conflict.
    for (std::size_t i = 0; i < outs.size(); ++i)
        if (std::none_of(outs.begin(), outs.begin() + i, [&](const Output& o) { return o.texture == outs[i].texture && (o.mip != outs[i].mip || o.layer != outs[i].layer); }))
            node.textures.push_back({outs[i].texture, GraphAccess::ColorWrite});
    if (depth) node.textures.push_back({depth, GraphAccess::DepthWrite});
    node.run = [this, &p, entry, pipe, inColor, outs, depth, isRaw, isEffect, keepScene, scene, indirect = packed.indirectBuf](gpu::CommandList& l) -> Status {
        const auto begin = [&]() -> Status {
            if (keepScene) {
                l.beginPass({{{graph.texture(scene.texture), std::nullopt}}, std::nullopt});
                if (auto e = impl.atm->drawCopy(l, *impl.materials, graph.texture(inColor), scene.format, Curve::None, ctx.stats)) return e;
                l.endPass();
            }
            gpu::RenderPass pass;
            for (const auto& out : outs) pass.colors.push_back({graph.texture(out.texture), keepScene && out.texture == scene.texture ? std::nullopt : clearOf(out), {}, out.mip, out.layer});
            if (depth) pass.depth = gpu::DepthAttachment{graph.texture(depth), p.clearDepth.value_or(false) || graph.undefined(depth) ? std::optional(1.0f) : std::nullopt};
            l.beginPass(pass);
            return {};
        };
        const auto& out = outs[0];  // All have its size.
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
