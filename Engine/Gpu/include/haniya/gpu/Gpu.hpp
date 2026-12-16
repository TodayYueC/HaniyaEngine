#pragma once
// haniya_gpu: the engine's thin rendering hardware interface (D-003). Modelled on Vulkan 1.3
// concepts; no Vulkan, VMA or SDL type appears in this header. G01 covers instance and device
// selection, buffers, render targets, graphics pipelines, command recording, readback and
// presentation. G02 adds bindless tables, pipeline caches, multiple queues and the upload ring.
#include <haniya/base/Result.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace haniya::platform { class Window; }

namespace haniya::gpu {
using base::Error;
using base::Result;

enum class AdapterKind { Discrete, Integrated, Virtual, Cpu, Other };

// Optional capabilities. Required ones (Vulkan 1.3 core: dynamic rendering, synchronization2,
// timeline semaphores, descriptor indexing, buffer device address) are checked, not listed.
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
    std::uint32_t errors = 0, warnings = 0;
    std::vector<std::string> messages;  // the first 64 validation messages, in order
};

enum class Format : std::uint8_t { RGBA8Unorm, BGRA8Unorm, RGBA8Srgb, BGRA8Srgb, RGBA16Float, D32Float };
enum class VertexFormat : std::uint8_t { Float, Float2, Float3, Float4, UByte4Norm };

enum BufferUsage : std::uint32_t {
    Vertex = 1, Index = 2, Uniform = 4, Storage = 8, TransferSource = 16, TransferDestination = 32,
};
enum class Memory : std::uint8_t { Device, Upload, Readback };

enum TextureUsage : std::uint32_t { RenderTarget = 1, DepthTarget = 2, Sampled = 4, CopySource = 8, CopyDestination = 16 };

// Handles carry a generation. A destroyed or foreign handle is rejected, never reused silently.
struct BufferHandle { std::uint32_t index = 0, generation = 0; explicit operator bool() const noexcept { return generation != 0; } };
struct TextureHandle { std::uint32_t index = 0, generation = 0; explicit operator bool() const noexcept { return generation != 0; } };
struct PipelineHandle { std::uint32_t index = 0, generation = 0; explicit operator bool() const noexcept { return generation != 0; } };

struct BufferDesc {
    std::uint64_t size = 0;
    std::uint32_t usage = 0;
    Memory memory = Memory::Device;
    std::string label;
};

struct TextureDesc {
    std::uint32_t width = 0, height = 0;
    Format format = Format::RGBA8Unorm;
    std::uint32_t usage = RenderTarget | CopySource;
    std::string label;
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
enum class Topology : std::uint8_t { Triangles, TriangleStrip, Lines };

struct ShaderStage {
    std::span<const std::uint32_t> spirv;
    std::string entry = "main";
};

struct GraphicsPipelineDesc {
    ShaderStage vertex, fragment;
    std::vector<VertexBinding> bindings;
    std::vector<VertexAttribute> attributes;
    std::vector<Format> colors;
    std::optional<Format> depth;
    Topology topology = Topology::Triangles;
    Cull cull = Cull::Back;
    bool blend = false;
    std::uint32_t pushConstantBytes = 0;  // visible to vertex and fragment stages, at most 128
    std::string label;
};

struct ColorAttachment {
    TextureHandle texture;
    std::optional<std::array<float, 4>> clear;  // empty = keep previous contents
};

struct DepthAttachment {
    TextureHandle texture;
    std::optional<float> clear;
};

struct RenderPass {
    std::vector<ColorAttachment> colors;
    std::optional<DepthAttachment> depth;
};

class Device;

// Records commands. One list belongs to one thread until it is submitted. Errors (stale handle,
// draw outside a pass) are latched and returned by Device::submit; later calls are ignored.
class CommandList {
public:
    CommandList(CommandList&&) noexcept;
    CommandList& operator=(CommandList&&) noexcept;
    ~CommandList();

    void beginPass(const RenderPass& pass);
    void endPass();
    void setPipeline(PipelineHandle pipeline);
    void setVertexBuffer(std::uint32_t binding, BufferHandle buffer, std::uint64_t offset = 0);
    void setIndexBuffer(BufferHandle buffer, std::uint64_t offset = 0, bool wide = true);
    void pushConstants(std::span<const std::byte> bytes, std::uint32_t offset = 0);
    void draw(std::uint32_t vertices, std::uint32_t instances = 1, std::uint32_t firstVertex = 0, std::uint32_t firstInstance = 0);
    void drawIndexed(std::uint32_t indices, std::uint32_t instances = 1, std::uint32_t firstIndex = 0,
                     std::int32_t vertexOffset = 0, std::uint32_t firstInstance = 0);

    struct Impl;
private:
    friend class Device;
    friend class Swapchain;
    explicit CommandList(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

class Swapchain;

class Device {
public:
    ~Device();
    const Adapter& adapter() const noexcept;

    Result<BufferHandle> createBuffer(const BufferDesc& desc, std::span<const std::byte> initial = {});
    Result<TextureHandle> createTexture(const TextureDesc& desc);
    Result<PipelineHandle> createPipeline(const GraphicsPipelineDesc& desc);
    std::optional<Error> destroy(BufferHandle buffer);
    std::optional<Error> destroy(TextureHandle texture);
    std::optional<Error> destroy(PipelineHandle pipeline);
    // Writes into an Upload buffer. Device buffers take their contents at creation in G01.
    std::optional<Error> write(BufferHandle buffer, std::span<const std::byte> bytes, std::uint64_t offset = 0);

    CommandList commands();
    // Executes the list and waits for completion (G02 adds asynchronous submission).
    std::optional<Error> submit(CommandList&& list);
    // Tightly packed rows, 4 bytes per pixel, for the 8-bit colour formats.
    Result<std::vector<std::uint8_t>> read(TextureHandle texture);

    Result<std::unique_ptr<Swapchain>> createSwapchain(platform::Window& window, bool vsync = true);

    struct Impl;
private:
    friend class Instance;
    friend class Swapchain;
    explicit Device(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Presents to a platform window. acquire returns the texture to draw into this frame; present
// submits the list that draws it. A resized or minimised window recreates the images.
class Swapchain {
public:
    ~Swapchain();
    Result<TextureHandle> acquire();
    std::optional<Error> present(CommandList&& list);
    Format format() const noexcept;
    std::uint32_t width() const noexcept;
    std::uint32_t height() const noexcept;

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
    Diagnostics diagnostics() const;

    struct Impl;
private:
    explicit Instance(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

const char* formatName(Format format) noexcept;
const char* kindName(AdapterKind kind) noexcept;
}
