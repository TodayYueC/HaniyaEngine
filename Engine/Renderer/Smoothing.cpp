// Graph nodes that smooth and scale the 3D image, and the state behind them.
#include "Smoothing.hpp"
#include "PipelineGraph.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace haniya::renderer::detail {

SmoothingState::~SmoothingState() {
    for (auto& [key, p] : pipelines) device->destroy(p);
    for (auto* pair : {&colour, &state})
        for (auto t : *pair)
            if (t) device->destroy(t);
    if (past) device->destroy(past);
}

Result<gpu::PipelineHandle> SmoothingState::pipeline(const Materials::Impl& materials, const char* fragment,
                                                     std::vector<gpu::Format> colours, std::optional<gpu::Format> depth, std::uint32_t samples) {
    const auto key = std::make_tuple(std::string(fragment), colours, depth, samples);
    if (auto it = pipelines.find(key); it != pipelines.end()) return it->second;
    const auto* vs = materials.smoothing.find("fullVertex");
    const auto* fs = materials.smoothing.find(fragment);
    gpu::GraphicsPipelineDesc d;
    d.vertex = {vs->spirv, vs->name};
    d.fragment = {fs->spirv, fs->name};
    d.colors = std::move(colours);
    if (depth) {
        d.depth = depth;
        d.depthCompare = gpu::CompareOp::Always;
        d.depthWrite = true;
    }
    d.cull = gpu::Cull::None;
    d.samples = samples;
    d.pushConstantBytes = sizeof(SmoothingPush);
    d.label = std::string("smoothing ") + fragment;
    HANIYA_TRY(p, device->createPipeline(d));
    pipelines.emplace(key, p);
    return p;
}

Status SmoothingState::resize(std::uint32_t w, std::uint32_t h) {
    if (w == width && h == height) return {};
    for (auto* pair : {&colour, &state})
        for (auto& t : *pair)
            if (t) device->destroy(std::exchange(t, {}));
    width = height = 0;
    for (int i = 0; i < 2; ++i) {
        HANIYA_TRY(c, device->createTexture({w, h, gpu::Format::RGBA16Float, gpu::RenderTarget | gpu::Sampled, "temporal colour"}));
        colour[i] = c;
        HANIYA_TRY(s, device->createTexture({w, h, gpu::Format::RGBA16Float, gpu::RenderTarget | gpu::Sampled, "temporal state"}));
        state[i] = s;
    }
    width = w;
    height = h;
    forget();
    return {};
}

void SmoothingState::forget() {
    views.clear();
    uniforms.clear();
    changed.clear();
    fresh.clear();
    snapshot = 0;
    draws = 0;
}

std::array<float, 2> SmoothingState::jitter(std::uint32_t draw) {
    const auto halton = [](std::uint32_t i, std::uint32_t base) {
        float f = 1, r = 0;
        for (; i; i /= base) {
            f /= static_cast<float>(base);
            r += f * static_cast<float>(i % base);
        }
        return r;
    };
    const auto i = draw % frames + 1;
    return {halton(i, 2) - .5f, halton(i, 3) - .5f};
}

Status drawFull(gpu::CommandList& list, gpu::PipelineHandle pipeline, const SmoothingPush& push, Stats& stats) {
    list.setPipeline(pipeline);
    list.pushConstants(std::as_bytes(std::span(&push, 1)));
    list.draw(3);
    ++stats.drawCalls;
    ++stats.inputTriangles;
    return {};
}

void PipelineGraphBuilder::addRestore(GraphTexture msColour, GraphTexture msDepth, bool everything) {
    bool colour = everything, depth = everything;
    for (const auto& p : opt.pipeline.passes) {
        if (p.slot != PassSlot::AfterOpaque) continue;
        colour |= targetsSceneColor(p);
        depth |= p.kind == PassKind::Graphics && p.depthName() == "sceneDepth" && p.depthWrite;
    }
    if (!colour && !depth) return;
    PassNode node;
    node.name = "scene.restore";
    node.hasSideEffects = true;  // the transparent part draws on, which the graph does not count as reading
    node.textures = {{currentColor, GraphAccess::Sampled}, {msColour, GraphAccess::ColorWrite}};
    if (depth) {
        node.textures.push_back({depthImage, GraphAccess::DepthRead});
        node.textures.push_back({msDepth, GraphAccess::DepthWrite});
    }
    node.after = barrierAfter;
    node.run = [this, msColour, msDepth, depth, source = currentColor, format = currentColorFmt](gpu::CommandList& l) -> Status {
        HANIYA_TRY(pipe, impl.smoothing->pipeline(*impl.materials, depth ? "restoreFragment" : "copyFragment", {format}, depth ? std::optional(ctx.depth.format) : std::nullopt, ctx.samples));
        SmoothingPush push;
        HANIYA_TRY(image, impl.device->bindless(graph.texture(source)));
        push.image = image;
        std::optional<gpu::DepthAttachment> target;
        if (depth) {
            HANIYA_TRY(d, impl.device->bindless(graph.texture(depthImage)));
            push.depth = d;
            target = gpu::DepthAttachment{graph.texture(msDepth), std::nullopt};
        }
        l.beginPass({{{graph.texture(msColour), std::nullopt}}, target});
        if (auto e = drawFull(l, pipe, push, ctx.stats)) return e;
        l.endPass();
        return {};
    };
    graph.addPass(std::move(node));
    barrierAfter = {"scene.restore"};
}

// Accumulates the image so far, jittered depth included, into the history and goes on with that.
Status PipelineGraphBuilder::addTemporal(bool drawnOverLater) {
    auto& s = *impl.smoothing;
    const auto motion = graph.createTexture("motion", {width, height, gpu::Format::RGBA16Float, gpu::RenderTarget | gpu::Sampled, "motion"});
    if (ctx.drawMotion) {
        PassNode node;
        node.name = "motion";
        node.textures = {{motion, GraphAccess::ColorWrite}, {depthImage, GraphAccess::DepthWrite}};
        for (const auto* t : ctx.packed.textures) node.textures.push_back({graph.importTexture(t->texture), GraphAccess::Sampled});
        for (const auto* b : ctx.packed.buffers) node.buffers.push_back({graph.importBuffer(b->buffer), GraphAccess::BufferRead});
        node.after = barrierAfter;
        node.run = [this, motion](gpu::CommandList& l) { return ctx.drawMotion(l, graph.texture(motion), graph.texture(depthImage)); };
        graph.addPass(std::move(node));
        barrierAfter = {"motion"};
    }
    const auto now = s.turn, before = 1 - s.turn;
    const auto outColour = graph.importTexture(s.colour[now], "temporal.colour"), outState = graph.importTexture(s.state[now], "temporal.state");
    const bool history = std::any_of(ctx.temporalViews.begin(), ctx.temporalViews.end(), [](const auto& v) { return !(v.push.flags & 1u); });
    PassNode node;
    node.name = "temporal";
    node.textures = {{currentColor, GraphAccess::Sampled}, {depthImage, GraphAccess::DepthRead},
                     {outColour, GraphAccess::ColorWrite}, {outState, GraphAccess::ColorWrite}};
    if (ctx.drawMotion) node.textures.push_back({motion, GraphAccess::Sampled});
    if (history) {
        node.textures.push_back({graph.importTexture(s.colour[before], "temporal.pastColour"), GraphAccess::Sampled});
        node.textures.push_back({graph.importTexture(s.state[before], "temporal.pastState"), GraphAccess::Sampled});
    }
    node.after = barrierAfter;
    node.run = [this, &s, motion, history, before, source = currentColor, outColour, outState](gpu::CommandList& l) -> Status {
        HANIYA_TRY(pipe, s.pipeline(*impl.materials, "temporalFragment", {gpu::Format::RGBA16Float, gpu::Format::RGBA16Float}));
        SmoothingPush base;
        HANIYA_TRY(image, impl.device->bindless(graph.texture(source)));
        HANIYA_TRY(depth, impl.device->bindless(graph.texture(depthImage)));
        base.image = image;
        base.depth = depth;
        if (ctx.drawMotion) { HANIYA_TRY(m, impl.device->bindless(graph.texture(motion))); base.motion = m; }
        // Unused without history, but a driver may still look at them.
        base.pastImage = base.pastState = image;
        if (history) {
            HANIYA_TRY(c, impl.device->bindless(s.colour[before]));
            HANIYA_TRY(d, impl.device->bindless(s.state[before]));
            base.pastImage = c;
            base.pastState = d;
        }
        base.sampler = ctx.linearSamplerSlot;
        base.frames = static_cast<float>(SmoothingState::frames);
        l.beginPass({{{graph.texture(outColour), std::nullopt}, {graph.texture(outState), std::nullopt}}, std::nullopt});
        const auto draw = [&](const TemporalView& v) {
            SmoothingPush push = v.push;
            std::memcpy(&push.image, &base.image, 6 * sizeof(std::uint32_t));
            push.frames = base.frames;
            l.setViewport(0, 0, static_cast<float>(width), static_cast<float>(height));
            l.setScissor(v.rect.x, v.rect.y, v.rect.width, v.rect.height);
            return drawFull(l, pipe, push, ctx.stats);
        };
        // Pixels outside every view still need a colour.
        if (ctx.temporalViews.size() != 1 || ctx.temporalViews[0].rect.width != width || ctx.temporalViews[0].rect.height != height) {
            TemporalView all{{0, 0, width, height}, {}};
            all.push.flags = 1;
            all.push.near = .1f;
            all.push.far = 1000;
            all.push.rect[2] = static_cast<float>(width);
            all.push.rect[3] = static_cast<float>(height);
            if (auto e = draw(all)) return e;
        }
        for (const auto& v : ctx.temporalViews)
            if (auto e = draw(v)) return e;
        l.endPass();
        return {};
    };
    graph.addPass(std::move(node));
    barrierAfter = {"temporal"};
    currentColor = outColour;
    currentColorFmt = gpu::Format::RGBA16Float;
    if (!drawnOverLater) return {};
    // Later passes may draw over the image; the history must stay as it is.
    const auto copy = graph.createTexture("temporal.copy", {width, height, gpu::Format::RGBA16Float, gpu::RenderTarget | gpu::Sampled, "scene colour"});
    return addFull("temporal.copy", "copyFragment", outColour, copy, gpu::Format::RGBA16Float, width, height, 0);
}

// One full-screen pass from `source` to `target`, which becomes the image so far.
Status PipelineGraphBuilder::addFull(std::string name, const char* fragment, GraphTexture source, GraphTexture target,
                                     gpu::Format format, std::uint32_t w, std::uint32_t h, std::uint32_t flags) {
    PassNode node;
    node.name = name;
    node.textures = {{source, GraphAccess::Sampled}, {target, GraphAccess::ColorWrite}};
    node.after = barrierAfter;
    node.run = [this, fragment, source, target, format, w, h, flags](gpu::CommandList& l) -> Status {
        HANIYA_TRY(pipe, impl.smoothing->pipeline(*impl.materials, fragment, {format}));
        HANIYA_TRY(image, impl.device->bindless(graph.texture(source)));
        SmoothingPush push;
        push.image = image;
        push.sampler = ctx.linearSamplerSlot;
        push.flags = flags;
        push.rect[2] = static_cast<float>(w);
        push.rect[3] = static_cast<float>(h);
        l.beginPass({{{graph.texture(target), std::nullopt}}, std::nullopt});
        if (auto e = drawFull(l, pipe, push, ctx.stats)) return e;
        l.endPass();
        return {};
    };
    graph.addPass(std::move(node));
    barrierAfter = {std::move(name)};
    currentColor = target;
    currentColorFmt = format;
    return {};
}

// From the finished image at render size to the target: edge blending, then the change of size.
Status PipelineGraphBuilder::addFinish() {
    if (displayImage == finalImage) return {};
    const std::uint32_t encoded = unorm ? 2u : 0u;
    const bool scaled = width != ctx.targetDesc.width || height != ctx.targetDesc.height;
    if (opt.antialias.post) {
        const auto out = !scaled ? finalImage
            : graph.createTexture("smooth", {width, height, displayFormat, gpu::RenderTarget | gpu::Sampled, "smoothed colour"});
        if (auto e = addFull("smooth", "edgeFragment", displayImage, out, scaled ? displayFormat : ctx.targetDesc.format, width, height, encoded))
            return e;
    }
    if (!scaled) return {};
    return addFull("resample", "resampleFragment", currentColor, finalImage, ctx.targetDesc.format, ctx.targetDesc.width, ctx.targetDesc.height, encoded);
}

// The scene's depth at the target's size, for readback.
Status PipelineGraphBuilder::addDepthReadback() {
    const auto resized = graph.createTexture("depth", {ctx.targetDesc.width, ctx.targetDesc.height, gpu::Format::R32Float,
                                                       gpu::RenderTarget | gpu::CopySource, "resized depth"});
    PassNode node;
    node.name = "depth";
    node.textures = {{depthImage, GraphAccess::DepthRead}, {resized, GraphAccess::ColorWrite}};
    node.after = barrierAfter;
    node.hasSideEffects = true;
    node.run = [this, resized](gpu::CommandList& l) -> Status {
        HANIYA_TRY(pipe, impl.smoothing->pipeline(*impl.materials, "depthFragment", {gpu::Format::R32Float}));
        HANIYA_TRY(depth, impl.device->bindless(graph.texture(depthImage)));
        SmoothingPush push;
        push.depth = depth;
        push.rect[2] = static_cast<float>(ctx.targetDesc.width);
        push.rect[3] = static_cast<float>(ctx.targetDesc.height);
        l.beginPass({{{graph.texture(resized), std::nullopt}}, std::nullopt});
        if (auto e = drawFull(l, pipe, push, ctx.stats)) return e;
        l.endPass();
        l.copyTextureToBuffer(graph.texture(resized), opt.depthReadback);
        return {};
    };
    graph.addPass(std::move(node));
    return {};
}

}  // namespace haniya::renderer::detail
