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
    GraphTexture finalImage, depthImage;
    GraphTexture shadowImage, lampImage;  // The first is there when any lamp or sun casts shadows, once they are drawn.
    GraphTexture displayImage;  // the tone-mapped 3D image: finalImage, or an input of addFinish
    gpu::Format displayFormat = ctx.targetDesc.format;
    std::map<std::string, GraphTexture> namedTargets;
    GraphTexture currentColor;  // what "sceneColor" names at this point of the build
    gpu::Format currentColorFmt = ctx.targetDesc.format;
    std::vector<std::string> barrierAfter;  // passes the next stage runs after
    PackedPass fogReads;
    bool fogBound = false;
    struct SceneSamples {
        GraphTexture colour, depth, of;  // `of` is the finished image that holds the average of `colour`
        bool depthStale = true;
    } samples;
    std::size_t restores = 0;
    bool backgroundDrawn = false;  // Passes before the scene drew on it, so the scene leaves it as it is.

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
    // The clear colour and the sky, ahead of the first pass that draws on them or reads them before the scene is drawn.
    void addBackground();
    Status addScene(bool needIntermediate, bool split, bool canvasLast);
    Status addEffects(const gpu::TextureDesc& sceneDesc, bool lastIsFinal);
    Status addPost(bool hasAfterPost);
    // Smoothing.cpp
    Status addTemporal(bool drawnOverLater);
    Status addFinish();
    Status addDepthReadback();
    void addReads(bool scene);  // Reads.cpp: those of the scene's colour, or of named targets.
    Status addFull(std::string name, const char* fragment, GraphTexture source, GraphTexture target, gpu::Format format, std::uint32_t w,
                   std::uint32_t h, std::uint32_t flags);
    // SceneSamples.cpp
    // Makes sure that the scene has images with samples, which hold the present picture and depth where these are kept.
    void useSamples(bool keepColour, bool keepDepth);
    void addRestore(bool depth);
    // What a pass with `multisample` draws into, beside its outputs; empty for one without, or when the scene has none.
    struct PassSamples {
        std::vector<GraphTexture> colours;
        GraphTexture depth;
        bool clearDepth = false, writesDepth = false;
    };
    Result<PassSamples> samplesOf(const RenderPassDesc& p, const std::vector<Output>& outs, GraphTexture depth);
    // Notes that a pass without samples drew into the picture or its depth.
    void drewFlat(const std::vector<Output>& outs, GraphTexture depth) {
        for (const auto& o : outs)
            if (o.texture == samples.of) samples.of = {};
        if (depth && depth == depthImage) samples.depthStale = true;
    }
    // A multisampled image; empty without multisampling.
    GraphTexture multisampled(std::string name, gpu::Format format, std::uint32_t usage, std::uint32_t w, std::uint32_t h);
    // Fills the buffer with the inputs of the fog shader, before the first drawing that has it.
    Status bindFog();
    // Declares what drawing the scene samples; `output` may itself be a material's texture.
    void readSceneInputs(PassNode& node, GraphTexture output);
    Result<std::uint32_t> shadowSlot(GraphTexture image) const;
    void readShadows(PassNode& node) const;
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
    // NativePasses.cpp
    Status nativeNode(const RenderPassDesc& p, PassNode& node);
    // Of a native pass: in the order of their names, whatever they hold.
    Result<std::vector<Output>> outputsOf(const RenderPassDesc& p) const;
    // Declares what a pass draws into.
    void drawInto(const std::vector<Output>& outs, const PassSamples& ms, GraphTexture depth, const RenderPassDesc& p, PassNode& node);
    // Begins to draw into it; `scene` first gets the picture that it takes the place of.
    Status beginOutputs(gpu::CommandList& l, const RenderPassDesc& p, const std::vector<Output>& outs, const PassSamples& ms, GraphTexture depth,
                        const std::optional<Output>& scene, GraphTexture old) const;
};

}  // namespace haniya::renderer::detail
