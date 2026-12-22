#pragma once
// Builds the frame's PassGraph for M2-C: user passes by slot (CustomPasses.cpp) around the shadow,
// scene, effect, post and canvas passes (PipelineGraph.cpp).
#include "CustomPasses.hpp"

namespace haniya::renderer::detail {

bool readsSceneColor(const RenderPassDesc& p);
bool readsSceneDepth(const RenderPassDesc& p);
bool targetsSceneColor(const RenderPassDesc& p);

// One graph build. Pass callbacks keep `this`, so the builder must outlive graph.execute().
struct PipelineGraphBuilder {
    PipelineGraphBuilder(Renderer::Impl& i, PipelineRunContext& c) : impl(i), ctx(c) {}

    Renderer::Impl& impl;
    PipelineRunContext& ctx;
    const Options& opt = ctx.options;
    PassGraph& graph = *ctx.graph;
    const std::uint32_t width = ctx.targetDesc.width, height = ctx.targetDesc.height;
    const bool unorm = isUnorm(ctx.targetDesc.format);
    GraphTexture finalImage, depthImage, shadowImage;
    std::map<std::string, GraphTexture> namedTargets;
    GraphTexture currentColor;  // what "sceneColor" names at this point of the build
    gpu::Format currentColorFmt = ctx.targetDesc.format;
    std::vector<std::string> barrierAfter;  // passes the next stage runs after

    Status build();
    // Adds the user passes of one slot, in declaration order.
    Status emitSlot(PassSlot slot);

private:
    struct Output {
        GraphTexture texture;
        gpu::Format format{};
        std::uint32_t width = 0, height = 0;
    };
    bool isLegacyEffect(const RenderPassDesc& p) const;
    Status addShadows();
    Status addScene(bool needIntermediate, bool split, bool canvasLast);
    Status addEffects(const gpu::TextureDesc& sceneDesc, bool lastIsFinal);
    Status addPost(bool hasAfterPost);
    // Declares what drawing the scene samples; `output` may itself be a material's texture.
    void readSceneInputs(PassNode& node, GraphTexture output);
    Result<std::uint32_t> shadowSlot(GraphTexture image) const;
    // An explicit output texture or named target; the current scene colour otherwise.
    Result<Output> outputOf(const RenderPassDesc& p) const;
    Status computeNode(const RenderPassDesc& p, PassNode& node);
    Status sceneViewNode(std::size_t passIndex, PassNode& node);
    Status graphicsNode(const RenderPassDesc& p, PassNode& node);
};

}  // namespace haniya::renderer::detail
