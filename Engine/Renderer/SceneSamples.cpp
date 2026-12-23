// Passes that draw with the samples of the scene, and what keeps the samples and the finished picture the same.
#include "PipelineGraph.hpp"
#include "Smoothing.hpp"

namespace haniya::renderer::detail {

GraphTexture PipelineGraphBuilder::multisampled(std::string name, gpu::Format format, std::uint32_t usage, std::uint32_t w, std::uint32_t h) {
    if (ctx.samples == 1) return {};
    gpu::TextureDesc desc{w, h, format, usage, "scene samples"};
    desc.samples = ctx.samples;
    return graph.createTexture(std::move(name), desc);
}

void PipelineGraphBuilder::useSamples(bool keepColour, bool keepDepth) {
    if (ctx.samples == 1) return;
    if (!samples.colour || graph.textureDesc(samples.colour).format != currentColorFmt) {
        samples.colour = multisampled("sceneSamples", currentColorFmt, gpu::RenderTarget, width, height);
        samples.of = {};
    }
    if (!samples.depth) {
        samples.depth = multisampled("depthSamples", ctx.depth.format, gpu::DepthTarget, width, height);
        samples.depthStale = true;
    }
    const bool depth = keepDepth && samples.depthStale;
    if (depth || (keepColour && samples.of != currentColor)) addRestore(depth);
    if (keepColour) samples.of = currentColor;
    if (keepDepth) samples.depthStale = false;
}

// The finished picture goes back into every sample: edges in it stay as they are, new ones are smooth again.
void PipelineGraphBuilder::addRestore(bool depth) {
    PassNode node;
    node.name = restores++ ? "scene.restore" + std::to_string(restores) : "scene.restore";
    node.hasSideEffects = true;  // what follows draws on, which the graph does not count as reading
    node.textures = {{currentColor, GraphAccess::Sampled}, {samples.colour, GraphAccess::ColorWrite}};
    if (depth) {
        node.textures.push_back({depthImage, GraphAccess::DepthRead});
        node.textures.push_back({samples.depth, GraphAccess::DepthWrite});
    }
    node.after = barrierAfter;
    node.run = [this, into = samples, depth, source = currentColor, format = currentColorFmt](gpu::CommandList& l) -> Status {
        HANIYA_TRY(pipe, impl.smoothing->pipeline(*impl.materials, depth ? "restoreFragment" : "copyFragment", {format}, depth ? std::optional(ctx.depth.format) : std::nullopt, ctx.samples));
        SmoothingPush push;
        HANIYA_TRY(image, impl.device->bindless(graph.texture(source)));
        push.image = image;
        std::optional<gpu::DepthAttachment> target;
        if (depth) {
            HANIYA_TRY(d, impl.device->bindless(graph.texture(depthImage)));
            push.depth = d;
            target = gpu::DepthAttachment{graph.texture(into.depth), std::nullopt};
        }
        l.beginPass({{{graph.texture(into.colour), std::nullopt}}, target});
        if (auto e = drawFull(l, pipe, push, ctx.stats)) return e;
        l.endPass();
        return {};
    };
    barrierAfter = {node.name};
    graph.addPass(std::move(node));
}

Result<PipelineGraphBuilder::PassSamples> PipelineGraphBuilder::samplesOf(const RenderPassDesc& p, const std::vector<Output>& outs, GraphTexture depth) {
    PassSamples out;
    if (!p.multisample || ctx.samples == 1) return out;
    const std::string path = "pipeline.pass." + p.name + ".multisample";
    const auto fresh = [&](GraphTexture t, bool cleared) { return cleared || !graph.written(t); };
    bool keepColour = false, sceneColour = false;
    for (const auto& o : outs) {
        if (gpu::numbersOf(o.format) != gpu::Numbers::Float)
            return Error{ErrorCode::InvalidValue, path, "a target of whole numbers has no average of samples"};
        if (o.texture == currentColor) {
            sceneColour = true;
            keepColour = !fresh(o.texture, o.clear.has_value());
        } else if (!fresh(o.texture, o.clear.has_value())) {
            return Error{ErrorCode::InvalidValue, path, "what the target holds has no samples to draw over; give a clearColor"};
        }
    }
    const bool sceneDepth = depth && depth == depthImage;
    out.clearDepth = p.clearDepth.value_or(false) || (depth && !sceneDepth && !graph.written(depth));
    if (depth && !sceneDepth && !out.clearDepth)
        return Error{ErrorCode::InvalidValue, path, "what the depth target holds has no samples to compare with; set clearDepth"};
    if (sceneColour || sceneDepth) useSamples(keepColour, sceneDepth && !out.clearDepth);
    if (sceneColour) samples.of = currentColor;
    if (sceneDepth) samples.depthStale = false;
    for (std::size_t i = 0; i < outs.size(); ++i)
        out.colours.push_back(outs[i].texture == currentColor ? samples.colour : multisampled(p.name + ".samples" + std::to_string(i), outs[i].format, gpu::RenderTarget, outs[i].width, outs[i].height));
    if (depth) out.depth = sceneDepth ? samples.depth : multisampled(p.name + ".depthSamples", ctx.depth.format, gpu::DepthTarget, outs[0].width, outs[0].height);
    // Without a change the finished depth stays free for the shader to read.
    out.writesDepth = depth && (p.depthWrite || out.clearDepth || p.pixels.stencil);
    return out;
}

}  // namespace haniya::renderer::detail
