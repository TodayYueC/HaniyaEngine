#pragma once
// Declarative GraphicsPass / ComputePass / named RT execution and unified M2-C PassGraph builder.
#include "Atmosphere.hpp"
#include "Ibl.hpp"
#include "PassGraph.hpp"
#include "RendererInternal.hpp"
#include "Smoothing.hpp"

#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace haniya::renderer::detail {

struct CustomPassState {
    gpu::Device* device = nullptr;
    std::map<std::pair<std::string, std::uint64_t>, gpu::PipelineHandle> computePipes;
    struct GfxKey {
        std::string name;
        bool effect = false;
        std::uint64_t generation = 0;
        std::vector<gpu::Format> formats;
        std::optional<gpu::Format> depth;
        std::vector<gpu::ColorState> states;
        render::CullMode cull{};
        bool depthTest = false, depthWrite = false;
        gpu::CompareOp compare{};
        std::optional<gpu::StencilState> stencil;
        auto operator<=>(const GfxKey&) const = default;
    };
    std::map<GfxKey, gpu::PipelineHandle> graphicsPipes;

    explicit CustomPassState(gpu::Device& d) : device(&d) {}
    ~CustomPassState();

    Result<gpu::PipelineHandle> computePipeline(const Materials::Impl& materials, const std::string& name);
    Result<gpu::PipelineHandle> graphicsPipeline(const Materials::Impl& materials, const RenderPassDesc& pass,
                                                 std::vector<gpu::Format> formats, std::vector<gpu::ColorState> states,
                                                 std::optional<gpu::Format> depth);
    // The entry of a graphics pass and whether it is Raw or a legacy effect.
    struct Shader {
        const Materials::Impl::Entry* entry = nullptr;
        bool raw = false, effect = false;
    };
    static Result<Shader> graphicsShader(const Materials::Impl& materials, const std::string& name);
};

struct PackedPass {
    gpu::BufferHandle indirectBuf;
    std::vector<std::pair<GraphTexture, GraphAccess>> texAccesses;
    std::vector<std::pair<GraphBuffer, GraphAccess>> bufAccesses;
};

// Where the scene is drawn: straight into the images, or into multisampled ones resolved into them.
struct SceneTargets {
    gpu::TextureHandle colour, depth, colourResolve, depthResolve;
    std::uint32_t mip = 0, layer = 0;  // of the colour that is kept
};

struct PipelineRunContext {
    const render::Frame& frame;
    gpu::CommandList& list;
    gpu::TextureHandle target;
    gpu::TextureDesc targetDesc;
    const Options& options;
    Stats& stats;
    const PackedMaterials& packed;
    const std::vector<std::string>& effects;
    std::uint32_t shadowLight = UINT32_MAX;
    std::uint32_t frameBufSlot = noTexture;
    gpu::BufferHandle skyParamsBuf;
    const SkyParamsGpu& skyParams;
    const std::string& activeSky;
    std::uint32_t linearSamplerSlot = 0;
    const Renderer::Impl::Work* mainView = nullptr;
    bool hasCanvas = false;
    bool hasIbl = false;
    std::vector<GraphTexture> iblReads;
    PassGraph* graph = nullptr;  // populated before IBL prepare so IBL and passes share one graph

    std::function<Status(gpu::CommandList&, gpu::TextureHandle)> drawShadows;
    // (list, targets, format, encode, opaque, transparent, inlineCanvas, shadowMap)
    std::function<Status(gpu::CommandList&, const SceneTargets&, gpu::Format, bool, bool, bool, bool, std::uint32_t)> drawScene;
    std::function<Status(gpu::CommandList&, std::size_t, const SceneTargets&, gpu::Format, bool, std::uint32_t, bool keepDepth)> drawOffscreen;
    std::function<Status(gpu::CommandList&, gpu::TextureHandle)> drawCanvas;
    std::function<Status(gpu::CommandList&, gpu::TextureHandle, gpu::TextureHandle)> drawMotion;  // empty when cameras and depth explain all motion
    const std::vector<TemporalView>& temporalViews;
    const Renderer::Impl::Depth& depth;
    std::uint32_t samples = 1, width = 0, height = 0;  // of the 3D image
};

// 8-bit targets without hardware sRGB encoding: shaders gamma-encode for them.
constexpr bool isUnorm(gpu::Format f) noexcept { return f == gpu::Format::RGBA8Unorm || f == gpu::Format::BGRA8Unorm; }
// 8-bit targets the hardware encodes for: shaders write linear colour.
constexpr bool isSrgb(gpu::Format f) noexcept { return f == gpu::Format::RGBA8Srgb || f == gpu::Format::BGRA8Srgb; }

std::uint32_t mapTargetUsage(render::TextureUsage u, render::PixelFormat f) noexcept;
Result<const GpuDevice::Impl::Object*> resolveResourceTex(Renderer::Impl& impl, const render::Frame& frame,
                                                          const Options& options, render::TextureHandle h,
                                                          std::string_view path);
Result<const GpuDevice::Impl::Object*> resolveResourceBuf(Renderer::Impl& impl, const render::Frame& frame,
                                                          const Options& options, render::BufferHandle h,
                                                          std::string_view path);
Result<std::pair<std::uint32_t, std::uint32_t>> offscreenPassExtent(
    Renderer::Impl& impl, const render::Frame& frame, const Options& options,
    const RenderPassDesc& pass, std::uint32_t mainW, std::uint32_t mainH);

Result<PackedPass> packPassBindings(
    Renderer::Impl& impl, PassGraph& graph, const render::Frame& frame,
    const Options& options, const RenderPassDesc& pass, const Materials::Impl::Entry* entry,
    const std::map<std::string, GraphTexture>& namedTargets, GraphTexture curSceneColor,
    GraphTexture depthImage, bool isEffect);

Result<std::pair<std::uint32_t, std::uint32_t>> uploadRuntimeBindings(
    Renderer::Impl& impl, PassGraph& graph, const render::Frame& frame, gpu::CommandList& list,
    const Options& options, const RenderPassDesc& pass, const Materials::Impl::Entry& entry,
    const std::map<std::string, GraphTexture>& namedTargets, GraphTexture curSceneColor,
    GraphTexture depthImage, bool isRaw);

Result<std::map<std::string, GraphTexture>> registerPipelineTargets(
    PassGraph& graph, const RenderPipelineDesc& pipeline, std::uint32_t width, std::uint32_t height, gpu::Format depth);

Result<std::vector<std::string>> recordPipelineGraph(Renderer::Impl& impl, PipelineRunContext& ctx);

}  // namespace haniya::renderer::detail
