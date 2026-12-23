#pragma once
// haniya_renderer: draws render::Frame snapshots with haniya_gpu (D-003, G03). It replaces the
// raylib FrameRenderer with the same contract: device objects behind render::DeviceCache, the
// standard material, named custom materials that keep their last good version when a compile
// fails, the canvas pass, independent viewports and an ID pass whose ids equal Frame picks.
// No Vulkan, Slang or raylib type appears here.
#include <haniya/gpu/Gpu.hpp>
#include <haniya/gpu/Shaders.hpp>
#include <haniya/render/Device.hpp>
#include <haniya/renderer/Pipeline.hpp>

#include <memory>
#include <string>
#include <vector>

namespace haniya::renderer {
using render::Error;
using render::ErrorCode;
using render::Status;
template<class T> using Result = render::Result<T>;

// CPU-only; call on the streaming worker to avoid filtering during upload.
Status prepareMipmaps(render::TextureData& texture);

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
    Result<bool> uploadAtlas(std::uint64_t object, const render::TextureData& texture) override;
    Result<bool> updateMesh(std::uint64_t object, const render::MeshData& mesh,
                            std::span<const render::VertexPatch> vertices,
                            std::span<const render::ByteRange> indices) override;
    Result<bool> updateBuffer(std::uint64_t object, const render::BufferData& buffer,
                              std::span<const render::ByteRange> ranges) override;
    void destroy(std::uint64_t object) override;
    std::size_t live() const;
    std::uint64_t uploadedBytes() const noexcept;
    std::uint64_t partialUploads() const noexcept;

    struct Impl;
private:
    friend class Renderer;
    std::unique_ptr<Impl> impl_;
};

enum class ShaderMode : std::uint8_t { Legacy, Hooks, Raw, Compute, Pass };

enum class ShaderHook : std::uint32_t {
    None = 0,
    Vertex = 1u << 0,
    Surface = 1u << 1,
    Light = 1u << 2,
    Sky = 1u << 3,
    Fog = 1u << 4,
    Ambient = 1u << 5,
};
constexpr ShaderHook operator|(ShaderHook a, ShaderHook b) noexcept {
    return static_cast<ShaderHook>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
constexpr ShaderHook operator&(ShaderHook a, ShaderHook b) noexcept {
    return static_cast<ShaderHook>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}
constexpr ShaderHook& operator|=(ShaderHook& a, ShaderHook b) noexcept { return a = a | b; }
constexpr bool hasHook(ShaderHook flags, ShaderHook bit) noexcept {
    return (static_cast<std::uint32_t>(flags) & static_cast<std::uint32_t>(bit)) != 0;
}

struct ShaderUniform {
    std::string name;
    render::UniformType type = render::UniformType::Float;
    bool operator==(const ShaderUniform&) const = default;
};

// A custom material: Legacy (`float4 shade(Surface s)`), Hooks (pluggable vertex/surface/light/ambient/sky/fog),
// or Raw (full vsMain + fsMain escape hatch). Keep name/code/params first for braced-init compat.
struct ShaderSource {
    std::string name, code;
    std::vector<std::string> params;
    ShaderMode mode = ShaderMode::Legacy;
    ShaderHook hooks = ShaderHook::None;
    std::vector<ShaderUniform> uniforms;
    std::vector<std::string> textures;
    std::vector<std::string> buffers;
    std::vector<std::string> attributes;
    std::vector<std::string> storageTextures;
};

// A post effect: Slang that defines `float4 effect(float2 uv)`. `source(uv)` samples the image so
// far (linear colour, uv (0, 0) at the top left) and `texel()` is the size of one pixel in uv.
// Effects run on the 3D image, in order, before the canvas.
struct EffectSource {
    std::string name, code;
};

// Compiled materials and effects by name. A failed compile reports `shader.<name>` with the user's line and
// keeps the last good version, so a typo never blanks the picture.
class Materials {
public:
    // create and both compile overloads require haniya_material_compiler. The compiler must
    // outlive the materials. Release players use bakedMaterials() from Baked.hpp instead.
    static Result<std::unique_ptr<Materials>> create(gpu::ShaderCompiler& compiler);
    ~Materials();
    Materials(const Materials&) = delete;
    Materials& operator=(const Materials&) = delete;
    Status compile(const ShaderSource& source);
    Status compile(const EffectSource& source);  // same rules; names are separate from materials
    bool has(std::string_view name) const;
    bool hasEffect(std::string_view name) const;
    std::size_t compilations() const;

    struct Impl;
private:
    friend class Renderer;
    explicit Materials(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// A material on its own, without a device: the SPIR-V and layout that Materials::compile would keep.
// Requires haniya_material_compiler. The same source gives the same bytes.
[[nodiscard]] Result<std::vector<std::uint8_t>> compileToBytes(gpu::ShaderCompiler& compiler, const ShaderSource& source);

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
    // Cascaded shadows for the first directional light with castShadows, fitted to the first 3D
    // view up to shadowDistance; shadowCascades maps of shadowSize pixels lie side by side in one
    // texture, so their product is limited by the adapter's texture size.
    bool shadows = true;
    // Point and spot lights use 16 x 9 x 24 clusters. Overflowing cells shade all
    // lights in order. False forces this reference path everywhere.
    bool clusteredLights = true;
    float shadowDistance = 60;
    std::uint32_t shadowSize = 1024;
    std::uint32_t shadowCascades = 3;
    float shadowBias = 1e-4f;      // light-space depth, 0..1 over a cascade
    float shadowNormalBias = 1.5f; // shadow texels along the surface normal
    bool measureCpu = false;
    // Optional 4-byte TransferDestination readback. Read only after this list is submitted.
    gpu::BufferHandle clusterOverflow{};
    // Optional TransferDestination readback of this draw's depth (width * height D32Float texels).
    gpu::BufferHandle depthReadback{};
    bool frustumCulling = true;
    bool traceBatches = false;
    // Optional M2-B scene-level sky and fog hook shaders, plus elapsed time in seconds.
    std::string skyShader;
    std::string fogShader;
    float time = 0.0f;
    // Optional M2-C default HDR/AgX/Bloom/fog/sky/IBL/LUT atmosphere (nullopt preserves legacy output).
    std::optional<Atmosphere> atmosphere;
    RenderPipelineDesc pipeline;
    // Optional resource store used to upload standalone LUT/pass textures & buffers not referenced by scene materials.
    const render::Resources* resources = nullptr;
};

// Rows of a camera's view-projection matrix as every pass uses it, without the jitter of temporal antialiasing.
void viewRows(const render::ViewItem& view, float aspect, float out[4][4]);

struct Stats {
    // Indirect draws recorded, and instances sent to GPU culling (after layer filtering).
    std::size_t drawCalls{}, instances{};
    std::size_t dispatches{}, inputTriangles{};  // Includes shadow passes, before GPU culling.
    // Instance records copied into the resident scene; zero when nothing moved or changed.
    std::size_t uploadedInstances{};
    // Material shaders drawn with the standard material, and effects left out, because they are
    // not compiled. The picture stays complete; callers show these names.
    std::vector<std::string> fallbacks;
    std::vector<std::string> passes;  // render graph passes that ran, in order
    // Disjoint CPU wall times (zero unless measureCpu). Excludes target, mesh and material
    // preparation before updateScene, local teardown on return and submission.
    double residentMs{};  // updateScene, including recording scene copies
    double viewsMs{};     // view/shadow batches, lighting data and transient buffer setup
    double commandsMs{};  // cull/cluster dispatch recording, pipeline setup and render graph
    std::size_t rebuiltInstances{};  // CPU instance records built, including unchanged ones
    std::vector<std::uint32_t> batchItems; // first item per non-shadow indirect draw, if requested
    std::size_t rebuiltPlans{};  // views and cascades whose batches were built anew, not kept from the last frame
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

    struct Impl;
private:
    std::unique_ptr<Impl> impl_;
};
}
