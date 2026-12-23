#pragma once
// Builds the frame's PassGraph for M2-C: user passes by slot (CustomPasses.cpp) around the shadow,
// scene, effect, post and canvas passes (PipelineGraph.cpp).
#include "CustomPasses.hpp"

namespace haniya::renderer::detail {

// One graph build. Pass callbacks keep `this`, so the builder must outlive graph.execute().
struct PipelineGraphBuilder {
    PipelineGraphBuilder(Renderer::Impl& i, PipelineRunContext& c) : impl(i), ctx(c) {}

    Renderer::Impl& impl;
    PipelineRunContext& ctx;
    const Options& opt = ctx.options;
    PassGraph& graph = *ctx.graph;
    const std::uint32_t width = ctx.width, height = ctx.height;
    const bool unorm = isUnorm(ctx.targetDesc.format);
    GraphTexture finalImage, depthImage, shadowImage;
    GraphTexture displayImage;  // the tone-mapped 3D image: finalImage, or an input of addFinish
    gpu::Format displayFormat = ctx.targetDesc.format;
    std::map<std::string, GraphTexture> namedTargets;
    GraphTexture currentColor;  // what "sceneColor" names at this point of the build
    gpu::Format currentColorFmt = ctx.targetDesc.format;
    std::vector<std::string> barrierAfter;  // passes the next stage runs after
    PackedPass fogReads;
    bool fogBound = false;

    Status build();
    // Adds the user passes of one slot, in declaration order.
    Status emitSlot(PassSlot slot);

private:
    struct Output {
        GraphTexture texture;
        gpu::Format format{};
        std::uint32_t width = 0, height = 0, mip = 0, layer = 0;
        gpu::ColorState state;
        std::optional<render::Color> clear;
    };
    bool isLegacyEffect(const RenderPassDesc& p) const;
    // Named in its textures, or read by its shader through source() and sceneDepth().
    bool readsSceneColor(const RenderPassDesc& p) const;
    bool readsSceneDepth(const RenderPassDesc& p) const;
    Status addShadows();
    Status addScene(bool needIntermediate, bool split, bool canvasLast);
    Status addEffects(const gpu::TextureDesc& sceneDesc, bool lastIsFinal);
    Status addPost(bool hasAfterPost);
    // Smoothing.cpp
    Status addTemporal(bool drawnOverLater);
    Status addFinish();
    Status addDepthReadback();
    Status addFull(std::string name, const char* fragment, GraphTexture source, GraphTexture target, gpu::Format format, std::uint32_t w,
                   std::uint32_t h, std::uint32_t flags);
    // After passes drew into the resolved scene: puts it back into the samples.
    void addRestore(GraphTexture msColour, GraphTexture msDepth, bool everything);
    // A multisampled image; empty without multisampling.
    GraphTexture multisampled(std::string name, gpu::Format format, std::uint32_t usage, std::uint32_t w, std::uint32_t h);
    // Fills the buffer with the inputs of the fog shader, before the first drawing that has it.
    Status bindFog();
    // Declares what drawing the scene samples; `output` may itself be a material's texture.
    void readSceneInputs(PassNode& node, GraphTexture output);
    Result<std::uint32_t> shadowSlot(GraphTexture image) const;
    // An explicit output texture or named target; the current scene colour otherwise.
    Result<Output> outputOf(const RenderPassDesc& p) const;
    Result<Output> outputOf(const render::PassOutput& o, const std::string& path) const;
    // What the shader writes, in its order: its declared outputs, or the one colour.
    Result<std::vector<Output>> outputsOf(const RenderPassDesc& p, const Materials::Impl::Entry& entry) const;
    void writeOutputs(const std::vector<Output>& outs, PassNode& node) const;
    // The depth the pass names, checked against the size of what it draws; empty when it names none.
    Result<GraphTexture> depthOf(const RenderPassDesc& p, const Output& beside) const;
    std::optional<std::array<float, 4>> clearOf(const Output& out) const;
    // Declares what the engine's lighting samples.
    void readLights(PassNode& node) const;
    Result<PassViewGpu> viewOf(const RenderPassDesc& p, std::uint32_t w, std::uint32_t h, GraphTexture shadows) const;
    // For shaders that include haniya/scene.slang: the buffer with it.
    Result<std::uint32_t> uploadView(gpu::CommandList& l, const RenderPassDesc& p, const Materials::Impl::Entry& entry, std::uint32_t w, std::uint32_t h, GraphTexture shadows) const;
    Status computeNode(const RenderPassDesc& p, PassNode& node);
    Status sceneViewNode(std::size_t passIndex, PassNode& node);
    Status graphicsNode(const RenderPassDesc& p, PassNode& node);
};

}  // namespace haniya::renderer::detail
