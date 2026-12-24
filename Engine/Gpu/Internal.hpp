#pragma once
// Private state shared by the Vulkan back end of haniya_gpu. Not installed, not included by users.
#include <haniya/gpu/Gpu.hpp>

#include <volk.h>
#include <vk_mem_alloc.h>

#include <array>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace haniya::gpu {
namespace detail {
using base::ErrorCode;

const char* resultName(VkResult r);
Error vkError(std::string path, std::string_view call, VkResult r);
inline Error stale(const std::string& where, const char* what) {
    return Error{ErrorCode::StaleHandle, where, std::string(what) + " handle is stale, foreign or already destroyed"};
}
Version unpack(std::uint32_t v);
VkFormat toVk(Format f);
std::optional<Format> fromVk(VkFormat f);
VkFormat toVk(VertexFormat f);
VkImageAspectFlags aspectsOf(Format f);
bool hasExtension(const std::vector<VkExtensionProperties>& list, const char* name);
inline std::uint64_t alignUp(std::uint64_t v, std::uint64_t a) { return (v + a - 1) / a * a; }

// Physical queue slots. Logical queues without a dedicated family map onto Graphics.
constexpr std::size_t QueueSlots = 3;
using Timeline = std::array<std::uint64_t, QueueSlots>;  // one value per physical queue slot
constexpr std::uint32_t NoSlot = UINT32_MAX;
constexpr int TextureBinding = 0, SamplerBinding = 1, BufferBinding = 2, StorageImageBinding = 3;

struct QueueValue {
    std::uint8_t slot = 0;
    std::uint64_t value = 0;
};

// Generation-checked slots. Generation 0 never names a live object.
template<class T> struct Pool {
    struct Slot { T value{}; std::uint32_t generation = 0; bool live = false; };
    std::vector<Slot> slots;
    std::vector<std::uint32_t> free;
    std::uint32_t count = 0;

    template<class H> H add(T value) {
        std::uint32_t index;
        if (!free.empty()) {
            index = free.back();
            free.pop_back();
        } else {
            index = static_cast<std::uint32_t>(slots.size());
            slots.emplace_back();
        }
        auto& slot = slots[index];
        slot.value = std::move(value);
        slot.live = true;
        if (++slot.generation == 0)
            slot.generation = 1;
        ++count;
        return H{index, slot.generation};
    }
    T* get(std::uint32_t index, std::uint32_t generation) {
        if (generation == 0 || index >= slots.size())
            return nullptr;
        auto& slot = slots[index];
        return slot.live && slot.generation == generation ? &slot.value : nullptr;
    }
    template<class H> T* get(H h) { return get(h.index, h.generation); }
    template<class H> std::optional<T> take(H h) {
        T* value = get(h);
        if (!value)
            return std::nullopt;
        auto& slot = slots[h.index];
        std::optional<T> out(std::move(slot.value));
        slot.value = T{};
        slot.live = false;
        free.push_back(h.index);
        --count;
        return out;
    }
};

// What every object remembers about the GPU work touching it.
struct Tracking {
    Timeline lastUse{};  // last submission per queue slot that referenced the object
    QueueValue ready;    // the upload batch that last wrote it
};

struct BufferObject : Tracking {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    void* mapped = nullptr;
    std::uint64_t size = 0;
    Memory memory = Memory::Device;
    std::uint32_t usage = 0;
    std::uint32_t slot = NoSlot;
    std::string label;
};

struct StorageView {
    std::uint32_t mip = 0, layer = 0;
    VkImageView view = VK_NULL_HANDLE;
    std::uint32_t slot = NoSlot;
};

struct TextureObject : Tracking {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;  // null for swapchain images
    Format format = Format::RGBA8Unorm;
    TextureDimension dimension = TextureDimension::Tex2D;
    std::uint32_t width = 0, height = 0, mips = 1, layers = 1, samples = 1, usage = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;  // after every submitted batch
    std::uint32_t slot = NoSlot;
    std::vector<StorageView> storageViews;
    std::vector<StorageView> targetViews;  // One level and layer each, to draw into; without slots.
    std::string label;
};

struct PipelineObject : Tracking {
    VkPipeline pipeline = VK_NULL_HANDLE;
    bool compute = false;
    std::uint32_t pushConstantBytes = 0;
    std::vector<Format> colors;
    std::optional<Format> depth;
    std::uint32_t samples = 1;
    bool lines = false;
};

struct SamplerObject : Tracking {
    VkSampler sampler = VK_NULL_HANDLE;
    std::uint32_t slot = NoSlot;
};

enum class Kind : std::uint8_t { Buffer, Texture, Pipeline, Sampler };
const char* kindText(Kind k);

// A command pool with the buffers allocated from it; reset as a whole when reused.
struct CommandPool {
    VkCommandPool pool = VK_NULL_HANDLE;
    std::uint32_t family = 0;
    std::vector<VkCommandBuffer> buffers;
    std::uint32_t used = 0;
    static constexpr std::uint32_t markerBlock = 64;
    std::vector<VkQueryPool> markers;  // One more block whenever a list needs it.
    std::vector<std::string> names;
    std::uint32_t listIndex = 0;
};

struct QueueState {
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t family = 0;
    VkSemaphore timeline = VK_NULL_HANDLE;
    std::uint64_t submitted = 0;
    std::uint32_t timestampBits = 0;
    bool graphics = false;  // can bind graphics state
};

struct Garbage {
    Timeline after{};
    std::uint64_t listSerial = 0;  // lists opened before this serial may still reference it
    std::function<void()> release;
};

struct Retired {
    QueueValue when;
    CommandPool pool;
};

// A region of the upload ring and the batch that reads it (value 0 = batch not yet submitted).
struct RingRegion {
    std::uint64_t begin = 0, end = 0;
    QueueValue when;
};

struct Ring {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    std::byte* mapped = nullptr;
    std::uint64_t size = 0;
    std::uint64_t head = 0;
    std::deque<RingRegion> regions;
};

struct UploadBatch {
    bool open = false;
    CommandPool pool;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    Timeline waits{};  // other queues' work the copies must follow
};

struct TextureUse {
    std::uint32_t index = 0, generation = 0;
    VkImageLayout first = VK_IMAGE_LAYOUT_UNDEFINED;  // layout the list expects on entry
    VkImageLayout last = VK_IMAGE_LAYOUT_UNDEFINED;   // layout it leaves behind
};

std::pair<VkPipelineStageFlags2, VkAccessFlags2> scope(VkImageLayout layout);
void imageBarrier(const VolkDeviceTable& vk, VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspects, VkImageLayout from, VkImageLayout to,
                  bool conservative);
void memoryBarrier(const VolkDeviceTable& vk, VkCommandBuffer cmd);
// Of uploads, valid on transfer-only queues: shader stages are not named; the semaphore (or the next
// submission's memory barrier) carries visibility to shaders.
void uploadBarrier(const VolkDeviceTable& vk, VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to);
// Records a copy of mip 0 to a host-visible buffer and makes it readable by the host.
void copyRegion(const VolkDeviceTable& vk, VkCommandBuffer cmd, const TextureObject& src, VkBuffer dst, const TextureRegion& region);
// Makes a copy visible to mapped reads by the host, after the wait for the submission and an invalidate.
void copiedForHost(const VolkDeviceTable& vk, VkCommandBuffer cmd, VkBuffer buffer);
}

namespace detail {
// Feature structures that an extension names, in one chain with those of the engine.
class FeatureChain {
public:
    // For asking when `into` is null, otherwise behind and into the engine's own, which start there.
    FeatureChain(const DeviceNeeds& needs, VkPhysicalDeviceFeatures2* into);
    VkPhysicalDeviceFeatures2* head() { return head_; }
    VkBool32& at(const DeviceFeature& feature);
private:
    std::byte* find(std::uint32_t type);
    std::vector<std::vector<std::byte>> blocks_;
    VkPhysicalDeviceFeatures2* head_;
};
// Names what the adapter lacks. An error for needs that make no sense on any.
Result<std::vector<std::string>> lacking(const VolkInstanceTable& vki, VkPhysicalDevice physical, const DeviceNeeds& needs);
}

struct Instance::Impl {
    VkInstance instance = VK_NULL_HANDLE;
    PFN_vkGetInstanceProcAddr gipa = nullptr;
    VolkInstanceTable vki{};  // per instance: two instances may enable different extensions
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    bool validating = false;
    bool presentation = false;
    Requirements requirements;
    std::vector<Adapter> adapters;
    std::vector<VkPhysicalDevice> physical;
    Result<const Adapter*> choose(std::optional<std::uint32_t> index) const;
    mutable std::mutex lock;
    Diagnostics diagnostics;
    ~Impl();
};

struct Device::Impl {
    using QueueValue = detail::QueueValue;
    Instance::Impl* instance = nullptr;
    Adapter adapter;
    DeviceNeeds needs;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkPhysicalDeviceLimits limits{};
    VkDevice device = VK_NULL_HANDLE;
    VolkDeviceTable vk{};
    VmaAllocator allocator = nullptr;
    std::array<detail::QueueState, detail::QueueSlots> queues{};
    std::array<std::uint8_t, 3> slotOf{0, 0, 0};  // logical Queue -> physical slot
    std::vector<std::uint32_t> families;          // distinct families in use (concurrent sharing)
    float maxAnisotropy = 1.0f;
    bool multiDrawIndirect = false, alphaToOne = false;
    bool independentBlend = false;

    // Guards the pools, object tracking, queues, garbage, the ring and the upload batch. Recording
    // threads take it shared for handle lookups; creation, destruction and submission take it
    // exclusively.
    mutable std::shared_mutex lock;
    detail::Pool<detail::BufferObject> buffers;
    detail::Pool<detail::TextureObject> textures;
    detail::Pool<detail::PipelineObject> pipelines;
    detail::Pool<detail::SamplerObject> samplers;
    std::vector<detail::Garbage> garbage;
    std::vector<detail::Retired> retired;
    detail::Ring ring;
    detail::UploadBatch batch;
    std::uint64_t uploadedBytes = 0;

    // Guards idle command pools and the set of open lists. Taken after `lock`, never before.
    std::mutex poolLock;
    std::unordered_map<std::uint32_t, std::vector<detail::CommandPool>> idle;  // by family
    std::set<std::uint64_t> openLists;
    std::uint64_t nextSerial = 1;

    // Bindless table.
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    BindlessLimits bindlessLimits;
    bool storageImageUpdateAfterBind = false;
    std::array<std::uint32_t, 4> nextSlot{};
    std::array<std::vector<std::uint32_t>, 4> freeSlots;

    VkPipelineCache cache = VK_NULL_HANDLE;
    bool cacheLoaded = false;

    bool timing = false, stageTiming = false;
    std::unordered_map<std::uint64_t, Result<std::vector<StageTime>>> stages;
    VkQueryPool queries = VK_NULL_HANDLE;
    static constexpr std::uint32_t timedSubmissions = 256;
    std::uint32_t nextQuery = 0;
    std::unordered_map<std::uint64_t, std::uint32_t> timed;  // (slot << 56 | value) -> first query

    ~Impl();
    // Nested, so it may use Device's private constructor.
    static std::unique_ptr<Device> wrap(std::unique_ptr<Impl> impl) { return std::unique_ptr<Device>(new Device(std::move(impl))); }

    // All below expect `lock` held exclusively unless noted.
    void collect(bool all = false);  // Of what waits to be freed as much as a millisecond allows, or all.
    void collectAll() {  // Without `lock`: before giving up for want of memory.
        std::unique_lock guard(lock);
        collect(true);
    }
    detail::Timeline completed() const;  // any lock state
    bool reached(QueueValue v) const;     // any lock state
    std::optional<Error> waitFor(const detail::Timeline& values, std::uint64_t timeout = UINT64_MAX) const;  // any lock state
    void defer(const detail::Tracking& t, std::function<void()> release);
    // Takes a live buffer out of the pool and defers its release; the caller holds `lock`
    // exclusively and has flushed the upload batch.
    void releaseBuffer(BufferHandle h);
    detail::CommandPool takePool(std::uint32_t family);  // takes poolLock
    void giveBack(detail::CommandPool pool);              // takes poolLock
    VkCommandBuffer nextBuffer(detail::CommandPool& pool);
    std::uint32_t allocateSlot(int binding);
    void freeSlot(int binding, std::uint32_t slot);
    void writeTexture(std::uint32_t slot, VkImageView view);
    void writeSampler(std::uint32_t slot, VkSampler sampler);
    void writeBuffer(std::uint32_t slot, VkBuffer buffer, std::uint64_t size);
    void writeStorageImage(std::uint32_t slot, VkImageView view);
    VkImageView createView(VkImage image, Format format, std::uint32_t mips,
                           TextureDimension dimension = TextureDimension::Tex2D, std::uint32_t layers = 1,
                           std::uint32_t usage = 0);
    VkImageView createStorageView(VkImage image, Format format, TextureDimension dimension, std::uint32_t mip, std::uint32_t layer);
    // One level and layer of a colour target, made when it is first drawn into.
    Result<VkImageView> targetView(TextureHandle h, std::uint32_t mip, std::uint32_t layer, const std::string& where);
    void destroyTexture(const detail::TextureObject& object);
    VkSharingMode sharing(bool shared, std::uint32_t& count, const std::uint32_t*& families) const;

    // Upload ring.
    std::optional<Error> openBatch();
    Result<std::uint64_t> ringAllocate(std::uint64_t bytes, std::uint64_t align);
    Result<QueueValue> flushBatch();
    Result<QueueValue> uploadBuffer(detail::BufferObject& b, std::span<const std::byte> bytes, std::uint64_t offset);
    Result<QueueValue> uploadTexture(detail::TextureObject& t, std::span<const std::byte> pixels, std::uint32_t mip,
                                     std::uint32_t x = 0, std::uint32_t y = 0, std::uint32_t w = 0, std::uint32_t h = 0,
                                     std::uint32_t layer = 0);

    struct SubmitExtras {
        std::vector<VkSemaphoreSubmitInfo> waits, signals;  // binary semaphores (swapchain)
    };
    Result<QueueValue> submitLists(std::vector<std::unique_ptr<CommandList::Impl>>& lists, const SubmitExtras& extras);
    Ticket ticket(QueueValue v) const;
    QueueValue resolve(Ticket t) const;
};

struct CommandList::Impl {
    Device::Impl* device = nullptr;
    Queue queue = Queue::Graphics;
    std::uint8_t slot = 0;
    std::uint64_t serial = 0;
    detail::CommandPool pool;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    std::optional<Error> error;
    bool inPass = false;
    bool submitted = false;
    std::shared_ptr<std::atomic<SubmissionState>> submission;
    bool hasPipeline = false, computePipeline = false;
    std::uint32_t passWidth = 0, passHeight = 0, passColorCount = 0;
    bool passHasDepth = false;
    std::uint32_t pipelineConstants = 0;
    std::vector<Format> passColors;
    std::optional<Format> passDepth;
    std::uint32_t passSamples = 1;
    std::vector<detail::TextureUse> textures;
    std::unordered_map<std::uint32_t, std::size_t> textureAt;          // texture index -> position in textures
    std::unordered_map<std::uint64_t, std::uint32_t> refs;            // (kind << 32 | index) -> generation
    std::vector<Ticket> waits;
    std::vector<BufferHandle> owned;  // destroyed at submission or when the list is dropped
    std::vector<std::function<void()>> after;  // run when the GPU is done with the list, or when it is dropped

    void fail(Error e) {
        if (!error)
            error = std::move(e);
    }
    bool reference(detail::Kind kind, std::uint32_t index, std::uint32_t generation, const char* where);
    // Moves the texture to `to` inside this list; the first use is resolved at submission.
    void transition(TextureHandle h, detail::TextureObject& t, VkImageLayout to);
    ~Impl();
};

namespace detail {
struct NativeAccess {
    static Device::Impl& device(const Device& d) { return *d.impl_; }
    static CommandList::Impl* commands(CommandList& l) { return l.impl_.get(); }
};
}
}
