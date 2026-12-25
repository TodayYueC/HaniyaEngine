// Graph nodes of user-declared compute, scene-view and graphics passes.
#include "PipelineGraph.hpp"
#include "ViewMath.hpp"

#include <haniya/render/Projection.hpp>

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
        if (slot < PassSlot::AfterOpaque && !backgroundDrawn && (targetsSceneColor(p) || readsSceneColor(p))) {
            if (!p.renderScene || !p.shader.empty()) addBackground();  // Otherwise the pass draws it itself.
            backgroundDrawn = true;
        }
        PassNode node;
        node.name = p.name;
        node.isGraphics = p.kind == PassKind::Graphics;
        node.after = p.after;
        node.before = p.before;
        if (auto e = !p.native.empty()            ? nativeNode(p, node)
                   : p.kind == PassKind::Compute ? computeNode(p, node)
                   : p.renderScene               ? sceneViewNode(pi, node)
                                                 : graphicsNode(p, node))
            return e;
        for (const auto& prev : barrierAfter)  // Now, for the pass may have put one before itself.
            if (std::find(node.after.begin(), node.after.end(), prev) == node.after.end())
                node.after.push_back(prev);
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

namespace {
template<class Output> Status sameSize(const std::vector<Output>& before, const Output& o, const std::string& where) {
    if (before.empty() || (o.width == before[0].width && o.height == before[0].height)) return {};
    return Error{ErrorCode::InvalidValue, where, "all outputs of a pass have one size; this one is " + std::to_string(o.width) + "x" + std::to_string(o.height) +
                                                     ", the first is " + std::to_string(before[0].width) + "x" + std::to_string(before[0].height)};
}
}  // namespace

Result<std::vector<PipelineGraphBuilder::Output>> PipelineGraphBuilder::outputsOf(const RenderPassDesc& p) const {
    std::vector<Output> out;
    if (p.outputs.empty()) {
        HANIYA_TRY(one, outputOf(p));
        out.push_back(std::move(one));
    }
    for (const auto& [name, to] : p.outputs) {
        const auto path = "pipeline.pass." + p.name + ".outputs." + name;
        HANIYA_TRY(one, outputOf(to, path));
        if (auto e = sameSize(out, one, path)) return *e;
        out.push_back(std::move(one));
    }
    return out;
}

Result<std::vector<PipelineGraphBuilder::Output>> PipelineGraphBuilder::outputsOf(const RenderPassDesc& p, const Materials::Impl::Entry& entry) const {
    const std::string path = "pipeline.pass." + p.name + ".outputs";
    static constexpr const char* words[]{"floating numbers", "int", "uint"};
    std::vector<Output> out;
    const auto add = [&](Output o, gpu::Numbers writes, const std::string& where) -> Status {
        if (const auto has = gpu::numbersOf(o.format); has != writes)
            return Error{ErrorCode::InvalidValue, where, std::string("the shader writes ") + words[int(writes)] + " and the target holds " + words[int(has)] +
                                                             (entry.outputs.empty() ? "; declare it in the shader, such as outputs: { id: \"uint\" }" : "")};
        if (auto e = sameSize(out, o, where)) return e;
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

void PipelineGraphBuilder::readLights(PassNode& node) const {
    if (shadowImage) node.textures.push_back({shadowImage, GraphAccess::Sampled});
    for (auto t : ctx.iblReads) node.textures.push_back({t, GraphAccess::Sampled});
}

// The camera a pass sees the scene with: its own, one of the frame's, or the main one.
Result<PassViewGpu> PipelineGraphBuilder::viewOf(const RenderPassDesc& p, std::uint32_t w, std::uint32_t h, GraphTexture shadows) const {
    PassViewGpu out{};
    out.frame = ctx.scene.frame;
    HANIYA_TRY(shadow, shadowSlot(shadows));
    out.hasShadowMap = shadow != noTexture;
    out.shadowMap = shadow != noTexture ? shadow : 0;
    out.views = noTexture;
    out.rect[2] = out.rect[3] = 1;
    render::Vec3 eye{};
    const auto* seen = ctx.mainView;
    if (p.viewIndex) {
        if (*p.viewIndex >= ctx.frame.views.size()) return Error{ErrorCode::OutOfRange, "pipeline.pass." + p.name + ".viewIndex", "viewIndex exceeds frame views"};
        const auto it = std::ranges::find_if(ctx.works, [&](const auto& work) { return work.view == &ctx.frame.views[*p.viewIndex] && !work.canvas && !work.shadow; });
        if (it == ctx.works.end()) return Error{ErrorCode::InvalidValue, "pipeline.pass." + p.name + ".viewIndex", "this view draws nothing of the scene"};
        seen = &*it;
    }
    if (p.camera) {
        if (auto e = render::validate(p.camera->lens)) return *e;
        viewRows({{}, p.camera->world, p.camera->lens}, static_cast<float>(w) / static_cast<float>(h), out.rows);
        eye = p.camera->world.origin;
        out.eye[3] = render::isParallel(p.camera->lens) ? 1.0f : 0.0f;
    } else if (seen) {
        std::memcpy(out.rows, seen->rows, sizeof out.rows);
        eye = seen->eye;
        out.eye[3] = render::isParallel(seen->view->lens) ? 1.0f : 0.0f;
        out.views = ctx.scene.views;
        out.clusters = ctx.scene.clusters;
        out.viewRecord = seen->viewIndex;
        if (!seen->offscreen) {
            const float size[]{static_cast<float>(width), static_cast<float>(height)};
            out.rect[0] = static_cast<float>(seen->rect.x) / size[0]; out.rect[1] = static_cast<float>(seen->rect.y) / size[1];
            out.rect[2] = static_cast<float>(seen->rect.width) / size[0]; out.rect[3] = static_cast<float>(seen->rect.height) / size[1];
        }
    } else {
        out.rows[0][0] = out.rows[1][1] = out.rows[2][2] = out.rows[3][3] = 1.0f;
    }
    out.eye[0] = eye.x; out.eye[1] = eye.y; out.eye[2] = eye.z;
    render::Matrix4 rows;
    std::memcpy(rows.data(), out.rows, sizeof rows);
    const auto back = render::inverse(rows);
    for (int i = 0; i < 16; ++i) out.back[i / 4][i % 4] = static_cast<float>(back[i]);
    return out;
}

Result<std::uint32_t> PipelineGraphBuilder::uploadView(gpu::CommandList& l, const RenderPassDesc& p, const Materials::Impl::Entry& entry,
                                                       std::uint32_t w, std::uint32_t h, GraphTexture shadows) const {
    if (!entry.readsScene) return noTexture;
    if (!ctx.mainView && !p.camera) return Error{ErrorCode::MissingInput, "pipeline.pass." + p.name, "shader '" + p.shader + "' includes haniya/scene.slang and there is no camera"};
    HANIYA_TRY(view, viewOf(p, w, h, shadows));
    HANIYA_TRY(buffer, impl.device->createBuffer({sizeof view, gpu::Storage, gpu::Memory::Device, "pass view"}, std::as_bytes(std::span(&view, 1))));
    l.use(buffer);
    l.release(buffer);
    return impl.device->bindless(buffer);
}

Status PipelineGraphBuilder::computeNode(const RenderPassDesc& p, PassNode& node) {
    HANIYA_TRY(pipe, impl.customPasses->computePipeline(*impl.materials, p.shader));
    const auto& entry = impl.materials->entries.at(p.shader);
    HANIYA_TRY(packed, packPassBindings(impl, graph, ctx.frame, opt, p, &entry, namedTargets, currentColor, depthImage, false));
    node.textures = std::move(packed.texAccesses);
    node.buffers = std::move(packed.bufAccesses);
    if (entry.readsScene) readLights(node);
    node.run = [this, &p, &entry, pipe, sc = currentColor, shadows = shadowImage](gpu::CommandList& l) -> Status {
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
        pc.frame = ctx.scene.frame;
        pc.texelX = 1.0f / static_cast<float>(width);
        pc.texelY = 1.0f / static_cast<float>(height);
        pc.time = opt.time;
        HANIYA_TRY(view, uploadView(l, p, entry, width, height, shadows));
        pc.view = view;
        l.pushConstants(std::as_bytes(std::span(&pc, 1)));
        l.dispatch(p.dispatch[0], p.dispatch[1], p.dispatch[2]);
        ++ctx.stats.dispatches;
        return {};
    };
    return {};
}

Status PipelineGraphBuilder::sceneViewNode(std::size_t passIndex, PassNode& node) {
    const auto& p = opt.pipeline.passes[passIndex];
    const std::string path = "pipeline.pass." + p.name;
    const Materials::Impl::Entry* entry = nullptr;
    std::vector<Output> outs;
    PackedPass packed;
    if (!p.shader.empty()) {
        const auto it = impl.materials->entries.find(p.shader);
        if (it == impl.materials->entries.end()) return Error{ErrorCode::MissingInput, path + ".shader", "unknown shader '" + p.shader + "'"};
        if (it->second.mode != ShaderMode::Hooks || !hasHook(it->second.hooks, ShaderHook::Output))
            return Error{ErrorCode::InvalidValue, path + ".shader", "'" + p.shader + "' has no output hook, which says what a pass with renderScene keeps of each surface"};
        entry = &it->second;
        HANIYA_TRY(all, outputsOf(p, *entry));
        outs = std::move(all);
        HANIYA_TRY(inputs, packInputs(impl, graph, ctx.frame, opt, p, path, *entry, namedTargets, currentColor, depthImage));
        packed = std::move(inputs);
    } else {
        HANIYA_TRY(one, outputOf(p));
        if (gpu::isInteger(one.format)) return Error{ErrorCode::InvalidValue, path, "the scene is drawn as colours, which a target of whole numbers cannot take"};
        outs.push_back(std::move(one));
    }
    const auto& out = outs[0];  // All have its size.
    HANIYA_TRY(named, depthOf(p, out));
    const GraphTexture depth = named ? named : graph.createTexture(node.name + ".depth",
        {out.width, out.height, ctx.depth.format, gpu::DepthTarget, "offscreen depth"});
    node.textures = std::move(packed.texAccesses);
    node.buffers = std::move(packed.bufAccesses);
    writeOutputs(outs, node);
    node.textures.push_back({depth, GraphAccess::DepthWrite});
    readSceneInputs(node, out.texture);
    // Depth that stays has no samples, and neither have the values of an output hook, which no average stands for.
    const bool keepDepth = named && p.clearDepth == false, smooth = !keepDepth && !entry;
    // Slots after the shadow pass see its cascades; `shadowImage` is still empty before it.
    const auto msColour = smooth ? multisampled(node.name + ".samples", out.format, gpu::RenderTarget, out.width, out.height) : GraphTexture{};
    const auto msDepth = smooth ? multisampled(node.name + ".depthSamples", ctx.depth.format, gpu::DepthTarget, out.width, out.height) : GraphTexture{};
    // Drawn before the scene and into its picture, it begins with the sky, and what the scene draws later it leaves out.
    const bool under = !entry && p.slot < PassSlot::AfterOpaque && out.texture == currentColor;
    const bool repeated = under && !p.camera && !p.viewIndex && opt.pipeline.scene != render::SceneQueue::Opaque && opt.pipeline.scene != render::SceneQueue::None;
    drewFlat(outs, named);
    if (msColour) {
        node.textures.push_back({msColour, GraphAccess::ColorWrite});
        node.textures.push_back({msDepth, GraphAccess::DepthWrite});
    }
    node.run = [this, passIndex, &p, entry, outs, depth, keepDepth, named = bool(named), msColour, msDepth, under, repeated, shadows = shadowImage, colour = currentColor](gpu::CommandList& l) -> Status {
        if (auto e = bindFog()) return e;
        const auto& out = outs[0];
        HANIYA_TRY(shadowMap, shadowSlot(shadows));
        const bool encode = !entry && isUnorm(out.format);
        SceneDraw draw{.clear = out.clear ? std::array<float, 4>{out.clear->r, out.clear->g, out.clear->b, out.clear->a} : ctx.clearColour(!encode),
                       .format = out.format, .encode = encode, .shadowMap = shadowMap, .queue = p.queue.value_or(entry || repeated ? render::SceneQueue::Opaque : render::SceneQueue::All),
                       .sky = p.renderSky || (under && !out.clear)};
        const auto far = keepDepth && !graph.undefined(depth) ? std::nullopt : std::optional(1.0f);
        if (msColour) {
            draw.samples = ctx.samples;
            draw.into = {{{graph.texture(msColour), draw.clear, graph.texture(out.texture), out.mip, out.layer}},
                         gpu::DepthAttachment{graph.texture(msDepth), far, named ? graph.texture(depth) : gpu::TextureHandle{}}};
            return ctx.drawScene(l, draw, passIndex);
        }
        if (!entry) {
            draw.into = {{{graph.texture(out.texture), draw.clear, {}, out.mip, out.layer}}, gpu::DepthAttachment{graph.texture(depth), far}};
            return ctx.drawScene(l, draw, passIndex);
        }
        draw.background = Background::None;
        draw.output = SceneOutput{p.shader, {}, {}};
        for (const auto& o : outs) {
            draw.output->formats.push_back(o.format);
            draw.output->states.push_back(o.state);
            draw.into.colors.push_back({graph.texture(o.texture), clearOf(o), {}, o.mip, o.layer});
        }
        draw.into.depth = gpu::DepthAttachment{graph.texture(depth), far};
        if (entry->extraBytes) {
            HANIYA_TRY(slots, uploadRuntimeBindings(impl, graph, ctx.frame, l, opt, p, *entry, namedTargets, colour, depthImage, false));
            draw.inputs = slots.first;
        }
        return ctx.drawScene(l, draw, passIndex);
    };
    return {};
}

void PipelineGraphBuilder::writeOutputs(const std::vector<Output>& outs, PassNode& node) const {
    // Several levels or layers of one texture are one use of it; the same one twice stays a conflict.
    for (std::size_t i = 0; i < outs.size(); ++i)
        if (std::none_of(outs.begin(), outs.begin() + i, [&](const Output& o) { return o.texture == outs[i].texture && (o.mip != outs[i].mip || o.layer != outs[i].layer); }))
            node.textures.push_back({outs[i].texture, GraphAccess::ColorWrite});
}

void PipelineGraphBuilder::drawInto(const std::vector<Output>& outs, const PassSamples& ms, GraphTexture depth, const RenderPassDesc& p, PassNode& node) {
    writeOutputs(outs, node);
    if (ms.colours.empty()) {
        if (depth) node.textures.push_back({depth, GraphAccess::DepthWrite});
        drewFlat(outs, depth && (p.depthWrite || p.clearDepth.value_or(false) || p.pixels.stencil) ? depth : GraphTexture{});
        return;
    }
    for (const auto image : ms.colours) node.textures.push_back({image, GraphAccess::ColorWrite});
    if (ms.depth) node.textures.push_back({ms.depth, GraphAccess::DepthWrite});
    if (ms.writesDepth) node.textures.push_back({depth, GraphAccess::DepthWrite});
}

Status PipelineGraphBuilder::beginOutputs(gpu::CommandList& l, const RenderPassDesc& p, const std::vector<Output>& outs, const PassSamples& ms, GraphTexture depth,
                                          const std::optional<Output>& scene, GraphTexture old) const {
    if (scene) {
        l.beginPass({{{graph.texture(scene->texture), std::nullopt}}, std::nullopt});
        if (auto e = impl.atm->drawCopy(l, *impl.materials, graph.texture(old), scene->format, Curve::None, ctx.stats)) return e;
        l.endPass();
    }
    gpu::RenderPass pass;
    if (!ms.colours.empty()) {
        for (std::size_t i = 0; i < outs.size(); ++i)
            pass.colors.push_back({graph.texture(ms.colours[i]), clearOf(outs[i]), graph.texture(outs[i].texture), outs[i].mip, outs[i].layer});
        if (depth) pass.depth = gpu::DepthAttachment{graph.texture(ms.depth), ms.clearDepth ? std::optional(1.0f) : std::nullopt, ms.writesDepth ? graph.texture(depth) : gpu::TextureHandle{}};
        l.beginPass(pass);
        return {};
    }
    for (const auto& out : outs) pass.colors.push_back({graph.texture(out.texture), scene && out.texture == scene->texture ? std::nullopt : clearOf(out), {}, out.mip, out.layer});
    if (depth) pass.depth = gpu::DepthAttachment{graph.texture(depth), p.clearDepth.value_or(false) || graph.undefined(depth) ? std::optional(1.0f) : std::nullopt};
    l.beginPass(pass);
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
    std::optional<Output> scene;
    if (readsSceneColor(p) || isEffect)
        for (auto& out : outs)
            if (out.texture == inColor) {
                if (p.multisample) return Error{ErrorCode::InvalidValue, "pipeline.pass." + p.name + ".multisample", "the pass reads the picture that it draws into; draw into a target instead"};
                const bool keep = !out.clear && !replacesTarget(p, *entry, isRaw, isEffect);
                currentColor = out.texture = graph.createTexture(p.name + ".color",
                    {width, height, currentColorFmt, gpu::RenderTarget | gpu::Sampled, "pass pingpong"});
                if (keep) scene = out;
            }
    std::vector<gpu::Format> formats;
    std::vector<gpu::ColorState> states;
    for (const auto& out : outs) formats.push_back(out.format), states.push_back(out.state);
    HANIYA_TRY(pipe, impl.customPasses->graphicsPipeline(*impl.materials, p, std::move(formats), std::move(states), depth ? std::optional(ctx.depth.format) : std::nullopt, p.multisample ? ctx.samples : 1u));
    HANIYA_TRY(ms, samplesOf(p, outs, depth));
    HANIYA_TRY(packed, packPassBindings(impl, graph, ctx.frame, opt, p, entry, namedTargets, inColor, depthImage, isEffect));
    node.textures = std::move(packed.texAccesses);
    node.buffers = std::move(packed.bufAccesses);
    if (isEffect) node.textures.push_back({inColor, GraphAccess::Sampled});
    if (entry->readsScene || isRaw) readLights(node);
    drawInto(outs, ms, depth, p, node);
    node.run = [this, &p, entry, pipe, ms, inColor, outs, depth, isRaw, isEffect, scene, indirect = packed.indirectBuf, shadows = shadowImage](gpu::CommandList& l) -> Status {
        const auto begin = [&] { return beginOutputs(l, p, outs, ms, depth, scene, inColor); };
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
            HANIYA_TRY(view, viewOf(p, out.width, out.height, shadows));
            Constants c{};
            std::memcpy(c.view, view.rows, sizeof c.view);
            std::memcpy(c.eye, view.eye, sizeof c.eye);
            c.frame = view.frame;
            c.hasShadowMap = view.hasShadowMap;
            c.shadowMap = view.shadowMap;
            c.views = view.views;
            c.viewRecord = view.viewRecord;
            c.clusters = view.clusters;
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
            pc.frame = ctx.scene.frame;
            pc.texelX = texelX; pc.texelY = texelY;
            pc.time = opt.time;
            HANIYA_TRY(view, uploadView(l, p, *entry, out.width, out.height, shadows));
            pc.view = view;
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
