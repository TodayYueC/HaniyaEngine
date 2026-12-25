#pragma once
// haniya_gpu: the engine's thin rendering hardware interface (D-003). Modelled on Vulkan 1.3
// concepts; no Vulkan, VMA or SDL type appears in this header.
//   G01: instance and device selection, buffers, render targets, graphics pipelines, command
//        recording, readback and presentation.
//   G02: asynchronous submission on timeline semaphores, graphics/compute/transfer queues,
//        automatic barriers between lists (so lists can be recorded on several threads), deferred
//        release, the upload ring, samplers and sampled textures with mipmaps, the bindless
//        resource table, compute pipelines, the pipeline cache, memory budgets and GPU timing.
#include <haniya/base/Result.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::platform { class Window; }
namespace haniya::gpu::detail { struct NativeAccess; }

namespace haniya::gpu {
using base::Error;
using base::Result;

enum class AdapterKind { Discrete, Integrated, Virtual, Cpu, Other };

// Optional capabilities. Required ones (Vulkan 1.3 core: dynamic rendering, synchronization2,
// timeline semaphores, buffer device address, update-after-bind descriptor indexing) are checked,
// not listed.
struct Features {
    bool meshShader = false;
    bool rayTracing = false;
    bool descriptorHeap = false;           // VK_EXT_descriptor_heap
    bool deviceGeneratedCommands = false;  // VK_EXT_device_generated_commands
};

struct Version {
    std::uint32_t major = 0, minor = 0, patch = 0;
    friend constexpr bool operator<(Version a, Version b) noexcept {
        return a.major != b.major ? a.major < b.major : a.minor != b.minor ? a.minor < b.minor : a.patch < b.patch;
    }
    std::string text() const;
};

struct Adapter {
    std::uint32_t index = 0;
    std::string name;
    AdapterKind kind = AdapterKind::Other;
    std::uint32_t vendor = 0, device = 0;
    Version api;
    std::string driver;
    std::uint64_t localMemory = 0;  // bytes of device-local heap
    Features features;
    bool dedicatedTransfer = false;  // a transfer-only queue family usable for uploads
    bool dedicatedCompute = false;   // a compute queue family without graphics
    bool drawIndirectCount = false;  // drawIndexedIndirectCount is available
    bool multiDrawIndirect = false;  // indirect draws take more than one record at once,
    std::uint32_t maxDraws = 1;      // and at most this many
    // Largest images the device can create, in pixels per side and array layers.
    std::uint32_t maxTextureSize = 0, maxCubeSize = 0, maxTextureLayers = 0, maxVolumeSize = 0;
    float maxPointSize = 1, maxLineWidth = 1;  // pixels
    std::uint32_t sampleCounts = 1;  // mask of the counts (1 | 2 | 4 ...) that work for colour and depth targets
    std::vector<std::string> missing;  // readable reasons this adapter cannot be used; empty = usable
    bool usable() const noexcept { return missing.empty(); }
};

struct Requirements {
    Version api{1, 3, 0};
    Features features;  // each true field must be supported
};

struct InstanceOptions {
    bool validation = false;     // enable VK_LAYER_KHRONOS_validation when it is installed
    bool presentation = false;   // enable surface extensions; needs platform::initialize first
    std::string loader;          // path of a Vulkan loader library; empty = the system loader
    Requirements requirements;
};

struct Diagnostics {
    std::uint32_t errors = 0, warnings = 0;  // validation and performance messages
    std::uint32_t notes = 0;                 // general loader messages (missing manifests and the like)
    std::vector<std::string> messages;       // the first 64 messages, in order
};

enum class Format : std::uint8_t {
    RGBA8Unorm, BGRA8Unorm, RGBA8Srgb, BGRA8Srgb, RGBA16Float, D32Float, R8Unorm, R32Uint, R32Float, RGBA32Float, RG8Unorm, R16Float,
    RG16Float, RG32Float, RG11B10Float, RGB10A2Unorm, R16Unorm, RG16Unorm, RGBA16Unorm,
    R8Uint, RG8Uint, RGBA8Uint, R16Uint, RG16Uint, RGBA16Uint, RG32Uint, RGBA32Uint,
    R8Sint, RG8Sint, RGBA8Sint, R16Sint, RG16Sint, RGBA16Sint, R32Sint, RG32Sint, RGBA32Sint,
    D32FloatS8,
    // Blocks of 4 x 4 texels, for sampling.
    BC1Unorm, BC1Srgb, BC2Unorm, BC2Srgb, BC3Unorm, BC3Srgb, BC4Unorm, BC4Snorm, BC5Unorm, BC5Snorm, BC6HUfloat, BC6HSfloat, BC7Unorm, BC7Srgb,
};
enum class VertexFormat : std::uint8_t {
    Float, Float2, Float3, Float4, UByte4Norm,
    Half, Half2, Half4, UByteNorm, UByte2Norm, UShort, UShort2, UShort4, UInt, UInt2, UInt3, UInt4,
};

enum BufferUsage : std::uint32_t {
    Vertex = 1, Index = 2, Uniform = 4, Storage = 8, TransferSource = 16, TransferDestination = 32, Indirect = 64,
};
enum class Memory : std::uint8_t { Device, Upload, Readback };

enum TextureUsage : std::uint32_t { RenderTarget = 1, DepthTarget = 2, Sampled = 4, CopySource = 8, CopyDestination = 16, StorageImage = 32 };
enum class TextureDimension : std::uint8_t { Tex2D, Cube, Tex2DArray, Tex3D };

// Graphics also runs compute and transfer work. Compute and Transfer use dedicated queue families
// when the adapter has them, so their work overlaps graphics; otherwise they share the graphics queue.
enum class Queue : std::uint8_t { Graphics, Compute, Transfer };

// Handles carry a generation. A destroyed or foreign handle is rejected, never reused silently.
struct BufferHandle { std::uint32_t index = 0, generation = 0; explicit operator bool() const noexcept { return generation != 0; } };
struct TextureHandle { std::uint32_t index = 0, generation = 0; explicit operator bool() const noexcept { return generation != 0; } };
struct PipelineHandle { std::uint32_t index = 0, generation = 0; explicit operator bool() const noexcept { return generation != 0; } };
struct SamplerHandle { std::uint32_t index = 0, generation = 0; explicit operator bool() const noexcept { return generation != 0; } };

// A point on a queue's timeline: work submitted up to it is complete once the ticket is done.
struct Ticket {
    Queue queue = Queue::Graphics;
    std::uint64_t value = 0;
    explicit operator bool() const noexcept { return value != 0; }
};

struct BufferDesc {
    std::uint64_t size = 0;
    std::uint32_t usage = 0;
    Memory memory = Memory::Device;
    std::string label;
    std::uint32_t native = 0;  // More VkBufferUsageFlags, for what extensions do with it.
};

struct TextureDesc {
    std::uint32_t width = 0, height = 0;
    Format format = Format::RGBA8Unorm;
    std::uint32_t usage = RenderTarget | CopySource;
    std::string label;
    std::uint32_t mips = 1;  // depth targets have one level and layer
    TextureDimension dimension = TextureDimension::Tex2D;
    std::uint32_t layers = 1;  // 1 for Tex2D, 6 for Cube, >=1 for Tex2DArray, the depth of Tex3D
    // Above 1 the texture is only a render or depth target; a pass resolves it into an ordinary one.
    std::uint32_t samples = 1;
};

// Part of one level and layer, which of a Tex3D is a slice of its depth. Without a size all from x and y on.
struct TextureRegion {
    std::uint32_t mip = 0, layer = 0, x = 0, y = 0, width = 0, height = 0;
};

enum class Filter : std::uint8_t { Nearest, Linear };
enum class AddressMode : std::uint8_t { Repeat, Mirror, Clamp };

struct SamplerDesc {
    Filter filter = Filter::Linear;
    Filter mipFilter = Filter::Linear;
    AddressMode address = AddressMode::Repeat;
    float anisotropy = 1.0f;  // clamped to the adapter's limit; 1 disables it
    std::string label;
    std::optional<AddressMode> addressV{};  // when it differs from address
    std::optional<Filter> magFilter{};      // close up, when it differs from filter
};

struct VertexAttribute {
    std::uint32_t location = 0;
    std::uint32_t binding = 0;
    VertexFormat format = VertexFormat::Float3;
    std::uint32_t offset = 0;
};

struct VertexBinding {
    std::uint32_t binding = 0;
    std::uint32_t stride = 0;
    bool perInstance = false;
};

enum class Cull : std::uint8_t { None, Back, Front };
enum class CompareOp : std::uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
// Colour blending: Alpha is src*a + dst*(1-a); Premultiplied is src + dst*(1-a); Additive is src*a + dst; Multiply is src*dst.
enum class Blend : std::uint8_t { Opaque, Alpha, Premultiplied, Additive, Multiply };
enum class BlendFactor : std::uint8_t {
    Zero, One, SrcColor, OneMinusSrcColor, DstColor, OneMinusDstColor, SrcAlpha, OneMinusSrcAlpha, DstAlpha, OneMinusDstAlpha,
};
enum class BlendOp : std::uint8_t { Add, Subtract, ReverseSubtract, Min, Max };
struct BlendPart {
    BlendFactor src = BlendFactor::One, dst = BlendFactor::Zero;
    BlendOp op = BlendOp::Add;
    auto operator<=>(const BlendPart&) const = default;
};
// How one colour target takes what is drawn.
struct ColorState {
    BlendPart color, alpha;
    std::uint8_t channels = 15;  // Written ones; red is bit 0.
    auto operator<=>(const ColorState&) const = default;
};
ColorState colorState(Blend blend) noexcept;
enum class StencilOp : std::uint8_t { Keep, Zero, Replace, IncrementClamp, DecrementClamp, Invert, IncrementWrap, DecrementWrap };
struct StencilState {
    CompareOp compare = CompareOp::Always;
    std::uint8_t reference = 0, readMask = 255, writeMask = 255;
    StencilOp fail = StencilOp::Keep, depthFail = StencilOp::Keep, pass = StencilOp::Keep;
    auto operator<=>(const StencilState&) const = default;
};
// Points need a vertex shader that writes SV_PointSize.
enum class Topology : std::uint8_t { Triangles, TriangleStrip, Lines, Points };

struct ShaderStage {
    std::span<const std::uint32_t> spirv;
    std::string entry = "main";
    std::vector<std::pair<std::uint32_t, std::uint32_t>> constants{};  // Values of specialization constants by their id; those the shader does not have count for nothing.
};

// Every pipeline sees the bindless table as descriptor set 0 (see Device::bindless) and up to
// 128 bytes of push constants shared by all stages.
struct GraphicsPipelineDesc {
    ShaderStage vertex, fragment;
    std::vector<VertexBinding> bindings;
    std::vector<VertexAttribute> attributes;
    std::vector<Format> colors;
    std::optional<Format> depth;
    Topology topology = Topology::Triangles;
    Cull cull = Cull::Back;
    Blend blend = Blend::Opaque;
    std::vector<ColorState> colorStates;  // For each of colors, instead of blend.
    std::optional<StencilState> stencil;  // Needs a depth format with stencil.
    bool depthWrite = true;
    CompareOp depthCompare = CompareOp::LessEqual;
    float depthBias = 0, depthBiasSlope = 0;  // constant and slope-scaled, for shadow maps
    std::uint32_t pushConstantBytes = 0;  // a multiple of 4, at most 128
    std::string label;
    std::uint32_t samples = 1;  // of the pass targets
    // Turns the fragment's alpha into how many samples it covers; the target then stores alpha 1
    // where the adapter can do that.
    bool alphaToCoverage = false;
};

struct ComputePipelineDesc {
    ShaderStage compute;
    std::uint32_t pushConstantBytes = 0;
    std::string label;
};

// One level of one layer, tightly packed; for a Tex3D, of one slice.
struct TexturePixels {
    std::span<const std::byte> pixels;
    std::uint32_t mip = 0, layer = 0;
};

struct ColorAttachment {
    TextureHandle texture;
    std::optional<std::array<float, 4>> clear;  // empty = keep previous contents
    TextureHandle resolve{};  // takes the average of the samples when the pass ends
    std::uint32_t mip = 0, layer = 0;  // Of the texture that is kept: resolve, if there is one.
};

struct DepthAttachment {
    TextureHandle texture;
    std::optional<float> clear;  // The stencil, where there is one, becomes 0 with it.
    TextureHandle resolve{};  // takes the depth of the first sample when the pass ends
};

struct RenderPass {
    std::vector<ColorAttachment> colors;
    std::optional<DepthAttachment> depth;
};

class Device;

enum class SubmissionState { Recording, Submitted, Abandoned };

// Records commands for one queue. A list belongs to one thread until it is submitted; several
// threads may record their own lists at once. Image layouts and memory hazards between lists are
// resolved at submission, so a list never needs to know what ran before it. Within one list,
// barrier() orders shader writes before later reads. Errors (stale handle, draw outside a pass)
// are latched and returned by Device::submit; later calls are ignored.
class CommandList {
public:
    CommandList(CommandList&&) noexcept;
    CommandList& operator=(CommandList&&) noexcept;
    ~CommandList();

    // Lazily observes this recording across moves. Submitted means queued, not GPU-complete;
    // dropped or rejected lists become Abandoned. A moved-from list returns an empty pointer.
    [[nodiscard]] std::shared_ptr<const std::atomic<SubmissionState>> submissionState() const;

    void beginPass(const RenderPass& pass);
    void endPass();
    void setPipeline(PipelineHandle pipeline);  // graphics inside a pass, compute outside
    void setVertexBuffer(std::uint32_t binding, BufferHandle buffer, std::uint64_t offset = 0);
    void setIndexBuffer(BufferHandle buffer, std::uint64_t offset = 0, bool wide = true);
    void pushConstants(std::span<const std::byte> bytes, std::uint32_t offset = 0);
    void draw(std::uint32_t vertices, std::uint32_t instances = 1, std::uint32_t firstVertex = 0, std::uint32_t firstInstance = 0);
    void drawIndexed(std::uint32_t indices, std::uint32_t instances = 1, std::uint32_t firstIndex = 0,
                     std::int32_t vertexOffset = 0, std::uint32_t firstInstance = 0);
    // Pixel rectangles with the origin at the top left, inside the current pass. beginPass resets
    // both to the whole target.
    void setViewport(float x, float y, float width, float height, float minDepth = 0, float maxDepth = 1);
    void setScissor(std::int32_t x, std::int32_t y, std::uint32_t width, std::uint32_t height);
    // Clears a pixel rectangle of every colour attachment and/or the depth attachment of the pass.
    // Integer targets take the colour's bit pattern (0.0f clears to 0).
    void clearRect(std::optional<std::array<float, 4>> color, std::optional<float> depth, std::int32_t x, std::int32_t y,
                   std::uint32_t width, std::uint32_t height);
    // Front faces wind counter-clockwise unless set otherwise (for instances with negative scale).
    // setPipeline restores counter-clockwise.
    void setFrontFace(bool clockwise);
    void setLineWidth(float pixels);  // Up to Adapter::maxLineWidth. Every pipeline that draws lines starts with 1.
    // Arguments are VkDrawIndirectCommand / VkDrawIndexedIndirectCommand records in an Indirect
    // buffer. The Count form reads the number of draws from countBuffer, capped at maxCount.
    void drawIndirect(BufferHandle buffer, std::uint64_t offset, std::uint32_t count, std::uint32_t stride = 16);
    void drawIndexedIndirect(BufferHandle buffer, std::uint64_t offset, std::uint32_t count, std::uint32_t stride = 20);
    void drawIndexedIndirectCount(BufferHandle buffer, std::uint64_t offset, BufferHandle countBuffer, std::uint64_t countOffset,
                                  std::uint32_t maxCount, std::uint32_t stride = 20);
    void dispatch(std::uint32_t x, std::uint32_t y = 1, std::uint32_t z = 1);
    void copyBuffer(BufferHandle source, std::uint64_t sourceOffset, BufferHandle destination, std::uint64_t destinationOffset,
                    std::uint64_t bytes);
    // Graphics list, outside a pass. Copies a region of a CopySource to offset 0 of a TransferDestination
    // Readback buffer, tightly packed; of a depth format the depth, 4 bytes per texel.
    // No conversion or wait. Read the buffer after the submission ticket completes.
    void copyTextureToBuffer(TextureHandle source, BufferHandle destination, const TextureRegion& region = {});
    // Declares a resource reached through its bindless index, outside a pass. The list then keeps
    // it alive, waits for its uploads, and (for a Sampled texture) makes it readable by shaders.
    void use(TextureHandle texture);
    // Declares a StorageImage texture reached through binding 3, outside a pass, on a graphics
    // list; transitions it to VK_IMAGE_LAYOUT_GENERAL and orders earlier writes.
    void useStorage(TextureHandle texture);
    void use(BufferHandle buffer);
    void use(SamplerHandle sampler);
    // Hands a buffer to the list, for per-frame data: the handle stays valid while the list is
    // recorded and the buffer is destroyed at submission (released once the GPU is done with it),
    // or when the list is dropped unsubmitted.
    void release(BufferHandle buffer);
    // Orders all earlier work in this list before all later work (outside a pass).
    void barrier();
    // Stage boundaries outside passes. The first marker starts the clock. Later names
    // describe the interval ending there. No commands unless stageTiming is enabled.
    void timestamp(std::string_view name);
    // The submission waits until this ticket (from another queue or an upload) is done.
    void waitFor(Ticket ticket);

    struct Impl;
private:
    friend class Device;
    friend class Swapchain;
    friend struct detail::NativeAccess;
    explicit CommandList(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

class Swapchain;
// The images a window should get: sRGB ones take linear colour, UNORM ones take it as it is shown.
// The other kind is used when the window does not offer the wanted one; see Swapchain::format().
enum class SwapchainColour : std::uint8_t { Linear, Shown };

// What a device has to offer beyond what the engine itself uses, for native extensions; see Native.hpp.
struct DeviceFeature {
    std::string name;  // for messages
    std::uint32_t structure = 0, size = 0, offset = 0;  // VkStructureType, sizeof, and where its VkBool32 is
    bool operator==(const DeviceFeature&) const = default;
};
struct DeviceNeeds {
    std::vector<std::string> extensions;
    std::vector<DeviceFeature> features;
    std::uint32_t meshUsage = 0, bufferUsage = 0;  // VkBufferUsageFlags that the renderer adds to meshes and to buffers of the game
    bool operator==(const DeviceNeeds&) const = default;
};

struct DeviceOptions {
    std::optional<std::uint32_t> adapter;    // empty = first usable discrete, then integrated, then any
    std::uint64_t uploadRing = 16ull << 20;  // bytes of the persistently mapped upload ring
    std::vector<std::byte> pipelineCache;    // from Device::pipelineCache; invalid data is ignored
    bool timing = false;                     // GPU timestamps around every graphics/compute submission
    bool stageTiming = false;                // also collect the markers of command lists
    DeviceNeeds needs{};
};

struct StageTime {
    std::uint32_t list{};  // position in the submission
    std::string name;
    double milliseconds{};
};

struct BindlessLimits {
    std::uint32_t textures = 0, samplers = 0, buffers = 0, storageImages = 0;
};

struct MemoryHeap {
    std::uint64_t size = 0;
    std::uint64_t budget = 0;  // what the process may use now (VK_EXT_memory_budget when present)
    std::uint64_t usage = 0;   // what the process uses now
    std::uint64_t allocated = 0;  // bytes in haniya_gpu allocations
    bool deviceLocal = false;
};

struct DeviceStats {
    std::uint32_t buffers = 0, textures = 0, pipelines = 0, samplers = 0;  // live objects
    std::uint32_t pendingReleases = 0;  // destroyed objects still waiting for the GPU
    std::uint64_t ringUsed = 0, ringSize = 0;
    std::uint64_t uploadedBytes = 0;    // through the ring since creation
    bool pipelineCacheLoaded = false;   // DeviceOptions::pipelineCache was accepted
};

class Device {
public:
    ~Device();
    const Adapter& adapter() const noexcept;
    const DeviceNeeds& needs() const noexcept;  // Those it was created with.

    // Device-memory buffers receive initial data through the upload ring; the first submission
    // that references the buffer waits for it. Upload and Readback buffers are written directly.
    Result<BufferHandle> createBuffer(const BufferDesc& desc, std::span<const std::byte> initial = {});
    Result<TextureHandle> createTexture(const TextureDesc& desc);
    Result<SamplerHandle> createSampler(const SamplerDesc& desc);
    Result<PipelineHandle> createPipeline(const GraphicsPipelineDesc& desc);
    Result<PipelineHandle> createPipeline(const ComputePipelineDesc& desc);
    // The handle is dead at once; the object is released when the GPU has finished every
    // submission that referenced it and no list recorded before the call is still open.
    std::optional<Error> destroy(BufferHandle buffer);
    std::optional<Error> destroy(TextureHandle texture);
    std::optional<Error> destroy(SamplerHandle sampler);
    std::optional<Error> destroy(PipelineHandle pipeline);

    // Writes into an Upload buffer after the GPU has finished reading it.
    std::optional<Error> write(BufferHandle buffer, std::span<const std::byte> bytes, std::uint64_t offset = 0);
    // Copies through the upload ring. The ticket is done when the data has landed; submissions
    // that reference the destination wait for it automatically. Textures take tightly packed rows
    // of one mip level and need CopyDestination usage; the layer of a Tex3D is a slice of its depth.
    Result<Ticket> upload(BufferHandle buffer, std::span<const std::byte> bytes, std::uint64_t offset = 0);
    Result<Ticket> upload(TextureHandle texture, std::span<const std::byte> pixels, std::uint32_t mip = 0, std::uint32_t layer = 0);
    // Tightly packed patch of a previously uploaded base level. A patch that cannot
    // be recorded in one piece returns Unsupported before touching the texture.
    Result<Ticket> uploadRegion(TextureHandle texture, std::uint32_t x, std::uint32_t y,
                                std::uint32_t width, std::uint32_t height, std::span<const std::byte> pixels, std::uint32_t layer = 0);
    // The first contents of a new resource, from any thread, which holds up neither the one that draws nor its
    // uploads. Returns once the adapter has them; nothing may use the resource before.
    std::optional<Error> fill(BufferHandle buffer, std::span<const std::byte> bytes);
    std::optional<Error> fill(TextureHandle texture, std::span<const TexturePixels> levels);
    // Submits pending uploads now (submit and wait also do this).
    Result<Ticket> flush();

    // The description a texture was created with (swapchain images report their current size).
    Result<TextureDesc> describe(TextureHandle texture) const;

    // Slots in the bindless table (descriptor set 0): binding 0 holds every Sampled texture,
    // binding 1 every sampler, binding 2 every Storage buffer, binding 3 every StorageImage 2D
    // subresource view (created lazily per (mip, layer) and released with the texture; a Tex3D has
    // one view of the whole volume per mip). Indices
    // are stable for the life of the object and are reused only after it has been released.
    Result<std::uint32_t> bindless(TextureHandle texture) const;
    Result<std::uint32_t> bindless(SamplerHandle sampler) const;
    Result<std::uint32_t> bindless(BufferHandle buffer) const;
    Result<std::uint32_t> storageBindless(TextureHandle texture, std::uint32_t mip = 0, std::uint32_t layer = 0);
    BindlessLimits bindlessLimits() const noexcept;
    // Inclusive workgroup count limits for dispatch, in X/Y/Z order.
    std::array<std::uint32_t, 3> dispatchLimits() const noexcept;

    CommandList commands(Queue queue = Queue::Graphics);
    // Submits lists of one queue in order, as one batch, and returns at once.
    Result<Ticket> submit(CommandList&& list);
    Result<Ticket> submit(std::span<CommandList> lists);
    std::optional<Error> wait(Ticket ticket, std::uint64_t timeoutNanoseconds = UINT64_MAX);
    bool done(Ticket ticket) const;
    std::optional<Error> waitIdle();

    // Tightly packed base-level bytes for any non-depth single-layer colour format (BGRA8 swaps to RGBA).
    Result<std::vector<std::uint8_t>> read(TextureHandle texture);
    // Contents of an Upload or Readback buffer once the GPU has finished with it.
    Result<std::vector<std::byte>> read(BufferHandle buffer);

    // Serialised pipeline cache for DeviceOptions::pipelineCache, tagged with this adapter.
    Result<std::vector<std::byte>> pipelineCache() const;
    std::vector<MemoryHeap> memory() const;
    DeviceStats stats() const;
    // GPU milliseconds between the start and end of the submission (needs DeviceOptions::timing).
    Result<double> gpuTime(Ticket ticket);
    Result<std::vector<StageTime>> stageTimes(Ticket ticket);

    Result<std::unique_ptr<Swapchain>> createSwapchain(platform::Window& window, bool vsync = true,
                                                       SwapchainColour colour = SwapchainColour::Linear);

    struct Impl;
private:
    friend class Instance;
    friend class Swapchain;
    friend struct detail::NativeAccess;
    explicit Device(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Presents to a platform window. acquire returns the texture to draw into this frame; present
// submits the list that draws it. A resized or minimised window recreates the images.
class Swapchain {
public:
    ~Swapchain();
    Result<TextureHandle> acquire();
    // Optional graphics completion ticket for retiring resources of the submitted frame.
    std::optional<Error> present(CommandList&& list, Ticket* completion = nullptr);
    Format format() const noexcept;
    std::uint32_t width() const noexcept;
    std::uint32_t height() const noexcept;
    // Takes effect on the next acquire. Off presents as soon as a frame is ready.
    void setVsync(bool enabled) noexcept;
    bool vsync() const noexcept;

    struct Impl;
private:
    friend class Device;
    explicit Swapchain(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

class Instance {
public:
    static Result<std::unique_ptr<Instance>> create(const InstanceOptions& options = {});
    ~Instance();
    const std::vector<Adapter>& adapters() const noexcept;
    bool validating() const noexcept;
    // Picks the adapter by index, or the first usable discrete, then integrated, then any.
    Result<std::unique_ptr<Device>> createDevice(std::optional<std::uint32_t> adapter = {});
    Result<std::unique_ptr<Device>> createDevice(const DeviceOptions& options);
    // What of the needs the adapter that createDevice would pick does not have, by name.
    Result<std::vector<std::string>> lacking(std::optional<std::uint32_t> adapter, const DeviceNeeds& needs) const;
    Diagnostics diagnostics() const;

    struct Impl;
private:
    explicit Instance(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

const char* formatName(Format format) noexcept;
std::string sampleCountText(std::uint32_t mask);  // Adapter::sampleCounts as "1, 2, 4 or 8"
const char* kindName(AdapterKind kind) noexcept;
const char* queueName(Queue queue) noexcept;
std::uint32_t bytesPerPixel(Format format) noexcept;  // Or per block.
std::uint32_t blockSize(Format format) noexcept;      // Texels along its edge: 4 for compressed formats, otherwise 1.
bool isDepth(Format format) noexcept;
bool hasStencil(Format format) noexcept;
// What a shader reads from a format or writes into it.
enum class Numbers : std::uint8_t { Float, Int, Uint };
Numbers numbersOf(Format format) noexcept;
bool isInteger(Format format) noexcept;  // Read without filtering, written without blending.
}
