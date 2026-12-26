#pragma once
// haniya_renderer: draws render::Frame snapshots with haniya_gpu (D-003, G03). It replaces the
// raylib FrameRenderer with the same contract: device objects behind render::DeviceCache, the
// standard material, named custom materials that keep their last good version when a compile
// fails, the canvas pass, independent viewports and an ID pass whose ids equal Frame picks.
// No Vulkan, Slang or raylib type appears here.
#include <haniya/gpu/Gpu.hpp>
#include <haniya/gpu/Shaders.hpp>
#include <haniya/render/Device.hpp>
#include <haniya/render/Shading.hpp>
#include <haniya/renderer/Native.hpp>
#include <haniya/renderer/Pipeline.hpp>

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace haniya::renderer {
using render::Error;
using render::ErrorCode;
using render::Status;
template<class T> using Result = render::Result<T>;

// Device objects for meshes and textures on a gpu::Device. Uploads go through the device's upload
// ring; destroyed objects are released once the GPU is done with them.
class GpuDevice final : public render::Device {
public:
    explicit GpuDevice(gpu::Device& device);
    ~GpuDevice() override;
    GpuDevice(const GpuDevice&) = delete;
    GpuDevice& operator=(const GpuDevice&) = delete;
    Result<std::uint64_t> upload(const render::MeshData& mesh) override;
    Result<std::uint64_t> upload(const render::TextureData& texture) override;
    Result<std::uint64_t> upload(const render::BufferData& buffer) override;
    Result<bool> updateTexture(std::uint64_t object, const render::TextureData& texture, std::span<const render::TextureRegion> regions) override;
    Result<bool> updateMesh(std::uint64_t object, const render::MeshData& mesh,
                            std::span<const render::VertexPatch> vertices,
                            std::span<const render::ByteRange> indices) override;
    Result<bool> updateBuffer(std::uint64_t object, const render::BufferData& buffer,
                              std::span<const render::ByteRange> ranges) override;
    // upload() in two steps. The first may run on any thread and takes all the time; take() belongs to the thread that draws.
    class Loaded;
    Result<std::shared_ptr<Loaded>> load(const render::MeshData& mesh) const;
    Result<std::shared_ptr<Loaded>> load(const render::TextureData& texture) const;
    Result<std::uint64_t> take(Loaded& loaded);
    void destroy(std::uint64_t object) override;
    std::size_t live() const;
    std::uint64_t uploadedBytes() const noexcept;
    std::uint64_t partialUploads() const noexcept;

    struct Impl;
private:
    friend class Renderer;
    std::unique_ptr<Impl> impl_;
};

using render::ShaderHook;
using render::ShaderMode;
using render::ShaderSource;
using render::ShaderTexture;
using render::ShaderUniform;
using render::hasHook;

// A post effect: Slang that defines `float4 effect(float2 uv)`. `source(uv)` samples the image so
// far (linear colour, uv (0, 0) at the top left) and `texel()` is the size of one pixel in uv.
// Effects run on the 3D image, in order, before the canvas.
struct EffectSource {
    std::string name, code;
};

// Compiled materials and effects by name. A failed compile reports `shader.<name>` with the user's line and
// keeps the last good version, so a typo never blanks the picture.
using SharedUniforms = std::map<std::string, render::UniformValue>;  // As in render::Frame.
// The value of an input: what the material or pass sets, or else the one all share. Null for neither.
template<class Own> const render::UniformValue* uniformOf(const Own& own, const SharedUniforms& shared, const std::string& name) {
    if (const auto it = own.find(name); it != own.end()) return &it->second;
    const auto it = shared.find(name);
    return it == shared.end() ? nullptr : &it->second;
}

class Materials {
public:
    // create and effects require haniya_material_compiler. The compiler must outlive the materials.
    // Release players use bakedMaterials() from Baked.hpp and the library of their game instead.
    static Result<std::unique_ptr<Materials>> create(gpu::ShaderCompiler& compiler);
    ~Materials();
    Materials(const Materials&) = delete;
    Materials& operator=(const Materials&) = delete;
    // From the library if it is there, else with the compiler, if there is one.
    Status compile(const ShaderSource& source);
    Status add(std::span<const std::uint8_t> library);  // See Library.hpp.
    Status compile(const EffectSource& source);  // same rules; names are separate from materials
    bool has(std::string_view name) const;
    // What a material lacks of the inputs its shader has, without drawing it. The error is at "material.<name>...".
    Status inputsOf(const render::MaterialData& material, std::string_view name, const SharedUniforms& shared) const;
    bool hasEffect(std::string_view name) const;
    std::size_t compilations() const;

    struct Impl;
private:
    friend class Renderer;
    friend void attachCompiler(Materials& materials, gpu::ShaderCompiler* compiler);
    explicit Materials(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Three independent ways to smooth the edges of the 3D image; everything off costs nothing.
struct Antialias {
    // Coverage samples per pixel of the scene passes: 1 is off, others must be in Adapter::sampleCounts.
    // Smooths the outlines of geometry and, through its alpha, of masked materials.
    std::uint32_t samples = 1;
    // Accumulates jittered frames, which also settles thin lines, shading and effects before tone
    // mapping. Moving things follow motion vectors; Frame::cut and Frame::jumps drop their history.
    bool temporal = false;
    // One pass after tone mapping that blends along visible edges, whatever drew them.
    bool post = false;
    bool restart = false;  // forget the accumulated frames before this one
    bool any() const noexcept { return samples > 1 || temporal || post; }
};

// What to copy to the CPU after a draw: a target of the pipeline by its name, "sceneColor" (linear, before the effects),
// "sceneDepth" (0 near to 1 far), "picture" (all of it, the canvas too), or a texture or buffer that shaders wrote.
struct ReadRequest {
    std::string target;
    render::TextureHandle texture{};
    gpu::TextureRegion region{};
    render::BufferHandle buffer{};
    std::uint64_t offset = 0, bytes = 0;  // Of the buffer; 0 bytes are all from the offset on.
};
// Its answer, which the caller owns: destroy the buffer after reading it.
struct Read {
    std::optional<Error> error;
    gpu::BufferHandle buffer{};  // Done with the submission of the list.
    std::uint32_t width = 0, height = 0;
    render::PixelFormat format{};
    bool swapped = false;  // Blue comes first; bytes() takes it back.
    Result<std::vector<std::uint8_t>> bytes(gpu::Device& device) const;  // Once the submission is done.
};

struct Options {
    bool threeD = true, canvas = true;
    Antialias antialias;
    // Size of the 3D image relative to the target. It is filtered to the target's size before the
    // canvas, which like pick ids always keeps the target's own pixels.
    float renderScale = 1;
    // Post effects by name, applied in order to the 3D image (never to pick ids). A missing name
    // is left out and reported as `effect.<name>`. With effects the 3D image is drawn into a
    // 16-bit float target first.
    std::vector<std::string> effects;
    render::Color clear = render::defaultClear;
    render::Vec3 ambient{.25f, .25f, .28f};
    // Cascaded shadows for the directional lights with castShadows, fitted to the first 3D
    // view up to shadowDistance; shadowCascades maps of shadowSize pixels lie side by side in one
    // texture, a row for each light, so their product is limited by the adapter's texture size.
    bool shadows = true;
    // Point and spot lights use 16 x 9 x 24 clusters. Overflowing cells shade all
    // lights in order. False forces this reference path everywhere.
    bool clusteredLights = true;
    float shadowDistance = 60;
    std::uint32_t shadowSize = 1024;
    std::uint32_t shadowCascades = 3;
    float shadowBias = 1e-4f;      // light-space depth, 0..1 over a cascade
    float shadowNormalBias = 1.5f; // shadow texels along the surface normal
    // Point and spot lights with castShadows share one square texture of shadowAtlas pixels, whose maps are as large as their
    // light is in the picture: up to lampShadowSize for a spot light and for each of the six sides of a point light.
    std::uint32_t lampShadowSize = 1024, shadowAtlas = 4096;
    std::uint32_t shadowSamples = 16;  // Of shadows that are soft because their light has a radius; each is taken twice.
    bool measureCpu = false;
    // Optional 4-byte TransferDestination readback. Read only after this list is submitted.
    gpu::BufferHandle clusterOverflow{};
    // Optional TransferDestination readback of this draw's depth (width * height D32Float texels).
    gpu::BufferHandle depthReadback{};
    bool frustumCulling = true;
    // How many pixels the shape of a mesh may be off for a coarser level of detail to be drawn; 0 always draws the full one.
    float levelOfDetail = 1;
    // One call for all the small meshes in a row that are drawn alike; off only to compare.
    bool mergeDraws = true;
    bool traceBatches = false;
    // Things whose material was never drawn are left out for the few frames that their pipelines take, instead of
    // holding up the frame. For windows; pictures that have to be complete wait.
    bool leaveUnready = false;
    // Optional M2-B scene-level sky and fog hook shaders, plus elapsed time in seconds.
    std::string skyShader;
    std::string fogShader;
    float time = 0.0f;
    // Optional M2-C default HDR/AgX/Bloom/fog/sky/IBL/LUT atmosphere (nullopt preserves legacy output).
    std::optional<Atmosphere> atmosphere;
    RenderPipelineDesc pipeline;
    // Optional resource store used to upload standalone LUT/pass textures & buffers not referenced by scene materials.
    const render::Resources* resources = nullptr;
    NativeRecorder native;  // For passes with `native`.
    std::vector<ReadRequest> reads;  // Answered in Stats::reads, in the same order. A failed one does not disturb the picture.
};

// Rows of a camera's view-projection matrix as every pass uses it, without the jitter of temporal antialiasing.
void viewRows(const render::ViewItem& view, float aspect, float out[4][4]);

struct Stats {
    // Indirect draws recorded, and instances sent to GPU culling (after layer filtering).
    std::size_t drawCalls{}, instances{};
    std::size_t lampMaps{};  // Shadow maps of point and spot lights that were drawn again.
    std::size_t dispatches{}, inputTriangles{};  // Includes shadow passes, before GPU culling.
    // Instance records copied into the resident scene; zero when nothing moved or changed.
    std::size_t uploadedInstances{};
    // Material shaders drawn with the standard material, and effects left out, because they are
    // not compiled. The picture stays complete; callers show these names.
    std::vector<std::string> fallbacks;
    std::size_t leftOut{};  // Draws for which Options::leaveUnready did that.
    std::vector<std::string> limits;  // What the graphics card draws smaller than asked for.
    std::vector<std::string> passes;  // render graph passes that ran, in order
    // Disjoint CPU wall times (zero unless measureCpu). Excludes target, mesh and material
    // preparation before updateScene, local teardown on return and submission.
    double residentMs{};  // updateScene, including recording scene copies
    double viewsMs{};     // view/shadow batches, lighting data and transient buffer setup
    double commandsMs{};  // cull/cluster dispatch recording, pipeline setup and render graph
    std::size_t rebuiltInstances{};  // CPU instance records built, including unchanged ones
    std::vector<std::uint32_t> batchItems; // first item per non-shadow indirect draw, if requested
    std::size_t rebuiltPlans{};  // views and cascades whose batches were built anew, not kept from the last frame
    std::vector<Read> reads;
    std::size_t iblRebuilds{};  // 1 when IBL cubemaps were recomputed this draw, 0 when cached/disabled
};

class Renderer {
public:
    Renderer(gpu::Device& device, GpuDevice& objects, render::DeviceCache& cache, Materials& materials);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    // Lists recorded by one renderer must be submitted in the order they were recorded: each
    // carries the scene changes since the previous one.
    // Records the colour image of the frame into a graphics list. 8-bit UNORM targets receive
    // gamma-encoded colour; sRGB and float targets receive linear colour. The frame must have been
    // prepared in the cache and stay alive until the list is submitted. On an error nothing usable
    // is recorded and the list should be dropped.
    Result<Stats> draw(const render::Frame& frame, gpu::CommandList& list, gpu::TextureHandle target, const Options& options = {});
    // Records pick ids into an R32Uint render target: the nearest pickable surface per pixel,
    // canvas on top, 0 where nothing is pickable.
    Result<Stats> drawIds(const render::Frame& frame, gpu::CommandList& list, gpu::TextureHandle target, const Options& options = {});

    // Graphics drivers take long to make a pipeline, up to a quarter of a second each. Whether all that a frame like
    // this takes are there; the rest is begun on other cores. Prepare the frame in the cache first. Cheap while the
    // options lead to the same shaders, passes and formats of images, whatever their numbers. draw() waits for what is missing.
    bool ready(const render::Frame& frame, gpu::Format target, const Options& options);
    void finish();  // Waits for what ready() found missing.
    // Whether frames may go on for a moment with the options `shown` while `wanted` is not ready: what `shown` names
    // still exists, and no pass runs too often or too seldom that leaves something behind for later frames.
    static bool standsIn(const Options& shown, const Options& wanted);
    // Begins what these materials take in the passes that are drawn now. The answer says whether all of it is there.
    std::function<bool()> expect(std::span<const render::MaterialData* const> coming);

    struct Impl;
private:
    std::unique_ptr<Impl> impl_;
};
}
