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
    Pipelines* pipes = nullptr;
    std::map<std::pair<std::string, std::uint64_t>, Pipe> computePipes;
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
        std::uint32_t samples = 1;
        auto operator<=>(const GfxKey&) const = default;
    };
    std::map<GfxKey, Pipe> graphicsPipes;

    explicit CustomPassState(Pipelines& p) : pipes(&p) {}

    Result<gpu::PipelineHandle> computePipeline(const Materials::Impl& materials, const std::string& name);
    Result<gpu::PipelineHandle> graphicsPipeline(const Materials::Impl& materials, const RenderPassDesc& pass,
                                                 std::vector<gpu::Format> formats, std::vector<gpu::ColorState> states,
                                                 std::optional<gpu::Format> depth, std::uint32_t samples);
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

// What a drawing of the scene does first where its views are.
enum class Background {
    Draw,   // Clears and draws the sky.
    Kept,   // Passes drew it. Only a view that lies on another one still gets its own.
    None,
};

// One drawing of the scene into images.
struct SceneDraw {
    gpu::RenderPass into{};
    std::array<float, 4> clear{};
    gpu::Format format{};  // of the colour, without an output
    bool encode = false;
    std::uint32_t samples = 1, shadowMap = noTexture;
    render::SceneQueue queue = render::SceneQueue::All;
    Background background = Background::Draw;
    bool sky = true;         // Part of the background.
    bool keepDepth = false;  // The background leaves the depth.
    bool canvas = false;     // On top of it.
    std::optional<SceneOutput> output{};
    std::uint32_t inputs = 0;  // the buffer with what the output's shader declares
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
    std::uint32_t cascadeWidth = 0, cascadeHeight = 0;
    gpu::TextureHandle lampAtlas{};
    const Constants& scene;  // the frame and its light clusters
    const std::deque<Renderer::Impl::Work>& works;
    gpu::BufferHandle skyParamsBuf;
    const SkyParamsGpu& skyParams;
    const std::string& activeSky;
    const std::string& activeFog;
    gpu::BufferHandle fogInputs;  // filled once the targets it names have textures
    const PackedPass& skyReads;
    std::uint32_t linearSamplerSlot = 0;
    const Renderer::Impl::Work* mainView = nullptr;
    bool hasCanvas = false;
    bool hasIbl = false;
    std::vector<GraphTexture> iblReads;
    PassGraph* graph = nullptr;  // populated before IBL prepare so IBL and passes share one graph

    std::function<Status(gpu::CommandList&, gpu::TextureHandle)> drawShadows;
    std::function<Status(gpu::CommandList&)> drawLamps;  // Empty when their maps are as they were.
    std::function<std::array<float, 4>(bool linear)> clearColour;
    // The views of the frame, or with an index the view of that pass.
    std::function<Status(gpu::CommandList&, const SceneDraw&, std::optional<std::size_t> pass)> drawScene;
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

// Whether it draws into the picture of the scene.
bool targetsSceneColor(const RenderPassDesc& p);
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

// Checks what is given to a shader against what it declares, and names what it reads. Without scene images it cannot read them.
Result<PackedPass> packInputs(
    Renderer::Impl& impl, PassGraph& graph, const render::Frame& frame, const Options& options,
    const render::ShaderInputs& inputs, const std::string& path, const Materials::Impl::Entry& entry,
    const std::map<std::string, GraphTexture>& namedTargets, GraphTexture curSceneColor = {}, GraphTexture depthImage = {});
// The same as the shader reads it, once the targets have textures.
Result<std::vector<std::byte>> inputBytes(
    Renderer::Impl& impl, PassGraph& graph, const render::Frame& frame, const Options& options,
    const render::ShaderInputs& inputs, const std::string& path, const Materials::Impl::Entry& entry,
    const std::map<std::string, GraphTexture>& namedTargets, GraphTexture curSceneColor = {}, GraphTexture depthImage = {});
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
