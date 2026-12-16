// Vulkan 1.3 backend of haniya_gpu, over volk (per-device function tables) and VMA.
#include <haniya/gpu/Gpu.hpp>
#include <haniya/platform/Window.hpp>

#include "Profile.hpp"

#include <volk.h>
#include <vk_mem_alloc.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <mutex>
#include <set>
#include <tuple>
#include <unordered_map>
#include <utility>

#if defined(_WIN32)
extern "C" __declspec(dllimport) void* __stdcall LoadLibraryA(const char*);
extern "C" __declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
#else
#include <dlfcn.h>
#endif

namespace haniya::gpu {
namespace {
using base::ErrorCode;

const char* resultName(VkResult r) {
    switch (r) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    default: return "VkResult";
    }
}

Error vkError(std::string path, std::string_view call, VkResult r) {
    return Error{ErrorCode::GpuFailure, std::move(path),
                 std::string(call) + " failed: " + resultName(r) + " (" + std::to_string(static_cast<int>(r)) + ")"};
}

Version unpack(std::uint32_t v) {
    return Version{VK_API_VERSION_MAJOR(v), VK_API_VERSION_MINOR(v), VK_API_VERSION_PATCH(v)};
}

VkFormat toVk(Format f) {
    switch (f) {
    case Format::RGBA8Unorm: return VK_FORMAT_R8G8B8A8_UNORM;
    case Format::BGRA8Unorm: return VK_FORMAT_B8G8R8A8_UNORM;
    case Format::RGBA8Srgb: return VK_FORMAT_R8G8B8A8_SRGB;
    case Format::BGRA8Srgb: return VK_FORMAT_B8G8R8A8_SRGB;
    case Format::RGBA16Float: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Format::D32Float: return VK_FORMAT_D32_SFLOAT;
    }
    return VK_FORMAT_UNDEFINED;
}

std::optional<Format> fromVk(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: return Format::RGBA8Unorm;
    case VK_FORMAT_B8G8R8A8_UNORM: return Format::BGRA8Unorm;
    case VK_FORMAT_R8G8B8A8_SRGB: return Format::RGBA8Srgb;
    case VK_FORMAT_B8G8R8A8_SRGB: return Format::BGRA8Srgb;
    case VK_FORMAT_R16G16B16A16_SFLOAT: return Format::RGBA16Float;
    default: return std::nullopt;
    }
}

VkFormat toVk(VertexFormat f) {
    switch (f) {
    case VertexFormat::Float: return VK_FORMAT_R32_SFLOAT;
    case VertexFormat::Float2: return VK_FORMAT_R32G32_SFLOAT;
    case VertexFormat::Float3: return VK_FORMAT_R32G32B32_SFLOAT;
    case VertexFormat::Float4: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case VertexFormat::UByte4Norm: return VK_FORMAT_R8G8B8A8_UNORM;
    }
    return VK_FORMAT_UNDEFINED;
}

bool isDepth(Format f) { return f == Format::D32Float; }

// Generation-checked slots. Generation 0 never names a live object.
template<class T> struct Pool {
    struct Slot { T value{}; std::uint32_t generation = 0; bool live = false; };
    std::vector<Slot> slots;
    std::vector<std::uint32_t> free;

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
        return H{index, slot.generation};
    }
    template<class H> T* get(H h) {
        if (h.generation == 0 || h.index >= slots.size())
            return nullptr;
        auto& slot = slots[h.index];
        return slot.live && slot.generation == h.generation ? &slot.value : nullptr;
    }
    template<class H> std::optional<T> take(H h) {
        T* value = get(h);
        if (!value)
            return std::nullopt;
        auto& slot = slots[h.index];
        std::optional<T> out(std::move(slot.value));
        slot.value = T{};
        slot.live = false;
        free.push_back(h.index);
        return out;
    }
};

struct BufferObject {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    void* mapped = nullptr;
    std::uint64_t size = 0;
    Memory memory = Memory::Device;
    std::uint32_t usage = 0;
};

struct TextureObject {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;  // null for swapchain images
    Format format = Format::RGBA8Unorm;
    std::uint32_t width = 0, height = 0, usage = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;  // as of the last completed submission
};

struct PipelineObject {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    std::uint32_t pushConstantBytes = 0;
    std::vector<Format> colors;
    std::optional<Format> depth;
};

std::string missingText(const char* what) { return std::string("missing ") + what; }

bool hasExtension(const std::vector<VkExtensionProperties>& list, const char* name) {
    return std::ranges::any_of(list, [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
}
}

std::string Version::text() const {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
}

const char* formatName(Format f) noexcept {
    switch (f) {
    case Format::RGBA8Unorm: return "rgba8";
    case Format::BGRA8Unorm: return "bgra8";
    case Format::RGBA8Srgb: return "rgba8-srgb";
    case Format::BGRA8Srgb: return "bgra8-srgb";
    case Format::RGBA16Float: return "rgba16f";
    case Format::D32Float: return "d32f";
    }
    return "unknown";
}

const char* kindName(AdapterKind k) noexcept {
    switch (k) {
    case AdapterKind::Discrete: return "discrete";
    case AdapterKind::Integrated: return "integrated";
    case AdapterKind::Virtual: return "virtual";
    case AdapterKind::Cpu: return "cpu";
    case AdapterKind::Other: return "other";
    }
    return "other";
}

// ---------------------------------------------------------------------------------------------
struct Instance::Impl {
    VkInstance instance = VK_NULL_HANDLE;
    VolkInstanceTable vki{};  // per instance: two instances may enable different extensions
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    bool validating = false;
    bool presentation = false;
    Requirements requirements;
    std::vector<Adapter> adapters;
    std::vector<VkPhysicalDevice> physical;
    mutable std::mutex lock;
    Diagnostics diagnostics;

    ~Impl() {
        if (messenger)
            vki.vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
        if (instance)
            vki.vkDestroyInstance(instance, nullptr);
    }
};

namespace {
VKAPI_ATTR VkBool32 VKAPI_CALL onMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT,
                                         const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    auto* impl = static_cast<Instance::Impl*>(user);
    std::scoped_lock guard(impl->lock);
    bool error = severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    (error ? impl->diagnostics.errors : impl->diagnostics.warnings)++;
    if (impl->diagnostics.messages.size() < 64)
        impl->diagnostics.messages.push_back(std::string(error ? "error: " : "warning: ") + (data && data->pMessage ? data->pMessage : ""));
    return VK_FALSE;
}

Adapter describe(const VolkInstanceTable& vki, VkPhysicalDevice pd, std::uint32_t index, const Requirements& need, bool presentation) {
    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
    vki.vkGetPhysicalDeviceProperties2(pd, &props);
    Adapter a;
    a.index = index;
    a.name = props.properties.deviceName;
    a.vendor = props.properties.vendorID;
    a.device = props.properties.deviceID;
    a.api = unpack(props.properties.apiVersion);
    a.driver = std::string(driver.driverName) + " " + driver.driverInfo;
    switch (props.properties.deviceType) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: a.kind = AdapterKind::Discrete; break;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: a.kind = AdapterKind::Integrated; break;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: a.kind = AdapterKind::Virtual; break;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: a.kind = AdapterKind::Cpu; break;
    default: a.kind = AdapterKind::Other; break;
    }
    VkPhysicalDeviceMemoryProperties memory;
    vki.vkGetPhysicalDeviceMemoryProperties(pd, &memory);
    for (std::uint32_t i = 0; i < memory.memoryHeapCount; ++i)
        if (memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            a.localMemory = std::max<std::uint64_t>(a.localMemory, memory.memoryHeaps[i].size);

    std::uint32_t count = 0;
    vki.vkEnumerateDeviceExtensionProperties(pd, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vki.vkEnumerateDeviceExtensionProperties(pd, nullptr, &count, extensions.data());
    a.features.meshShader = hasExtension(extensions, VK_EXT_MESH_SHADER_EXTENSION_NAME);
    a.features.rayTracing = hasExtension(extensions, VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME) &&
                            hasExtension(extensions, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
    a.features.descriptorHeap = hasExtension(extensions, "VK_EXT_descriptor_heap");
    a.features.deviceGeneratedCommands = hasExtension(extensions, "VK_EXT_device_generated_commands");

    if (a.api < need.api)
        a.missing.push_back("Vulkan " + a.api.text() + " < required " + need.api.text());
    if (a.api < Version{1, 3, 0}) {
        if (a.missing.empty())
            a.missing.push_back("Vulkan " + a.api.text() + " < required 1.3.0");
        return a;
    }
    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &v13};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12};
    vki.vkGetPhysicalDeviceFeatures2(pd, &features);
    if (!v13.dynamicRendering) a.missing.push_back(missingText("dynamicRendering"));
    if (!v13.synchronization2) a.missing.push_back(missingText("synchronization2"));
    if (!v12.timelineSemaphore) a.missing.push_back(missingText("timelineSemaphore"));
    if (!v12.bufferDeviceAddress) a.missing.push_back(missingText("bufferDeviceAddress"));
    if (!v12.descriptorIndexing || !v12.runtimeDescriptorArray || !v12.descriptorBindingPartiallyBound)
        a.missing.push_back(missingText("descriptorIndexing"));
    if (need.features.meshShader && !a.features.meshShader) a.missing.push_back(missingText("VK_EXT_mesh_shader"));
    if (need.features.rayTracing && !a.features.rayTracing) a.missing.push_back(missingText("ray tracing pipeline"));
    if (need.features.descriptorHeap && !a.features.descriptorHeap) a.missing.push_back(missingText("VK_EXT_descriptor_heap"));
    if (need.features.deviceGeneratedCommands && !a.features.deviceGeneratedCommands)
        a.missing.push_back(missingText("VK_EXT_device_generated_commands"));
    if (presentation && !hasExtension(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
        a.missing.push_back(missingText(VK_KHR_SWAPCHAIN_EXTENSION_NAME));

    vki.vkGetPhysicalDeviceQueueFamilyProperties(pd, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vki.vkGetPhysicalDeviceQueueFamilyProperties(pd, &count, families.data());
    bool graphics = std::ranges::any_of(families, [](auto& f) {
        return (f.queueFlags & VK_QUEUE_GRAPHICS_BIT) && (f.queueFlags & VK_QUEUE_COMPUTE_BIT);
    });
    if (!graphics)
        a.missing.push_back(missingText("graphics and compute queue"));
    return a;
}
}

Instance::Instance(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Instance::~Instance() = default;
const std::vector<Adapter>& Instance::adapters() const noexcept { return impl_->adapters; }
bool Instance::validating() const noexcept { return impl_->validating; }

Diagnostics Instance::diagnostics() const {
    std::scoped_lock guard(impl_->lock);
    return impl_->diagnostics;
}

Result<std::unique_ptr<Instance>> Instance::create(const InstanceOptions& options) {
    if (!options.loader.empty()) {
#if defined(_WIN32)
        void* library = LoadLibraryA(options.loader.c_str());
        void* entry = library ? reinterpret_cast<void*>(GetProcAddress(library, "vkGetInstanceProcAddr")) : nullptr;
#else
        void* library = dlopen(options.loader.c_str(), RTLD_NOW | RTLD_LOCAL);
        void* entry = library ? dlsym(library, "vkGetInstanceProcAddr") : nullptr;
#endif
        if (!entry)
            return Error{ErrorCode::GpuUnavailable, "gpu.loader",
                         "the Vulkan loader '" + options.loader + "' could not be loaded or has no vkGetInstanceProcAddr"};
        volkInitializeCustom(reinterpret_cast<PFN_vkGetInstanceProcAddr>(entry));
    } else if (volkInitialize() != VK_SUCCESS)
        return Error{ErrorCode::GpuUnavailable, "gpu.loader",
                     "the Vulkan loader (vulkan-1.dll / libvulkan.so.1) was not found; install a Vulkan 1.3 driver"};
    std::uint32_t loaderVersion = volkGetInstanceVersion();
    if (loaderVersion < VK_API_VERSION_1_3)
        return Error{ErrorCode::GpuUnavailable, "gpu.loader",
                     "the Vulkan loader is " + unpack(loaderVersion).text() + "; HaniyaEngine needs 1.3 or newer"};

    auto impl = std::make_unique<Impl>();
    auto& vki = impl->vki;
    impl->requirements = options.requirements;
    impl->presentation = options.presentation;

    std::uint32_t count = 0;
    vkEnumerateInstanceLayerProperties(&count, nullptr);
    std::vector<VkLayerProperties> layers(count);
    vkEnumerateInstanceLayerProperties(&count, layers.data());
    vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());

    std::vector<const char*> enabledLayers;
    std::vector<std::string> extensionNames;
    if (options.validation) {
        bool present = std::ranges::any_of(layers, [](auto& l) { return std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0; });
        if (present && hasExtension(available, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
            enabledLayers.push_back("VK_LAYER_KHRONOS_validation");
            extensionNames.emplace_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            impl->validating = true;
        }
    }
    if (options.presentation) {
        auto surface = platform::vulkanInstanceExtensions();
        if (surface.empty())
            return Error{ErrorCode::GpuUnavailable, "gpu.surface",
                         "no Vulkan surface extensions; call platform::initialize before creating a presenting instance"};
        for (auto& name : surface) {
            if (!hasExtension(available, name.c_str()))
                return Error{ErrorCode::GpuUnavailable, "gpu.surface", "the Vulkan driver lacks " + name};
            extensionNames.push_back(name);
        }
    }
    std::vector<const char*> extensions;
    for (auto& name : extensionNames)
        extensions.push_back(name.c_str());

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "HaniyaEngine";
    app.pEngineName = "HaniyaEngine";
    app.apiVersion = VK_API_VERSION_1_3;
    VkDebugUtilsMessengerCreateInfoEXT messenger{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    messenger.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                            VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    messenger.pfnUserCallback = onMessage;
    messenger.pUserData = impl.get();
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pNext = impl->validating ? &messenger : nullptr;
    info.pApplicationInfo = &app;
    info.enabledLayerCount = static_cast<std::uint32_t>(enabledLayers.size());
    info.ppEnabledLayerNames = enabledLayers.data();
    info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    VkResult r = vkCreateInstance(&info, nullptr, &impl->instance);
    if (r == VK_ERROR_INCOMPATIBLE_DRIVER)
        return Error{ErrorCode::GpuUnavailable, "gpu.driver", "no Vulkan 1.3 driver is installed (VK_ERROR_INCOMPATIBLE_DRIVER)"};
    if (r != VK_SUCCESS)
        return vkError("gpu.instance", "vkCreateInstance", r);
    volkLoadInstanceTable(&impl->vki, impl->instance);
    if (impl->validating)
        vki.vkCreateDebugUtilsMessengerEXT(impl->instance, &messenger, nullptr, &impl->messenger);

    vki.vkEnumeratePhysicalDevices(impl->instance, &count, nullptr);
    impl->physical.resize(count);
    vki.vkEnumeratePhysicalDevices(impl->instance, &count, impl->physical.data());
    if (count == 0)
        return Error{ErrorCode::GpuUnavailable, "gpu.adapter", "the Vulkan loader found no GPU; check the graphics driver"};
    for (std::uint32_t i = 0; i < count; ++i)
        impl->adapters.push_back(describe(vki, impl->physical[i], i, impl->requirements, impl->presentation));
    return std::unique_ptr<Instance>(new Instance(std::move(impl)));
}

// ---------------------------------------------------------------------------------------------
struct Device::Impl {
    Instance::Impl* instance = nullptr;
    Adapter adapter;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VolkDeviceTable vk{};
    VmaAllocator allocator = nullptr;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t family = 0;
    VkFence fence = VK_NULL_HANDLE;
    Pool<BufferObject> buffers;
    Pool<TextureObject> textures;
    Pool<PipelineObject> pipelines;
    std::mutex lock;  // guards pools and the queue
    // Command pools of finished lists, reset and reused by the next list.
    std::mutex idleLock;
    std::vector<std::pair<VkCommandPool, VkCommandBuffer>> idle;

    void release(BufferObject& b) {
        if (b.buffer)
            vmaDestroyBuffer(allocator, b.buffer, b.allocation);
        b = {};
    }
    void release(TextureObject& t) {
        if (t.view)
            vk.vkDestroyImageView(device, t.view, nullptr);
        if (t.allocation)
            vmaDestroyImage(allocator, t.image, t.allocation);
        t = {};
    }
    void release(PipelineObject& p) {
        if (p.pipeline)
            vk.vkDestroyPipeline(device, p.pipeline, nullptr);
        if (p.layout)
            vk.vkDestroyPipelineLayout(device, p.layout, nullptr);
        p = {};
    }

    ~Impl() {
        if (!device)
            return;
        vk.vkDeviceWaitIdle(device);
        for (auto& s : buffers.slots) if (s.live) release(s.value);
        for (auto& s : textures.slots) if (s.live) release(s.value);
        for (auto& s : pipelines.slots) if (s.live) release(s.value);
        for (auto& [pool, cmd] : idle)
            vk.vkDestroyCommandPool(device, pool, nullptr);
        if (fence)
            vk.vkDestroyFence(device, fence, nullptr);
        if (allocator)
            vmaDestroyAllocator(allocator);
        vk.vkDestroyDevice(device, nullptr);
    }

    std::optional<Error> runOnce(const std::function<void(VkCommandBuffer)>& record);
    VkImageView createView(VkImage image, Format format);
};

struct CommandList::Impl {
    Device::Impl* device = nullptr;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    std::optional<Error> error;
    bool inPass = false;
    PipelineObject* pipeline = nullptr;
    std::uint32_t passWidth = 0, passHeight = 0;
    std::vector<Format> passColors;
    std::optional<Format> passDepth;
    std::unordered_map<std::uint32_t, VkImageLayout> layouts;  // texture index -> layout after this list

    void fail(Error e) {
        if (!error)
            error = std::move(e);
    }
    // The pool goes back to the device. Its buffer is never pending here: submissions complete
    // before returning, and a presented list is released only after its frame fence signalled.
    ~Impl() {
        if (!pool)
            return;
        std::scoped_lock guard(device->idleLock);
        device->idle.emplace_back(pool, cmd);
    }
    VkImageLayout layoutOf(std::uint32_t index, const TextureObject& t) const {
        auto it = layouts.find(index);
        return it == layouts.end() ? t.layout : it->second;
    }
    void transition(TextureHandle h, TextureObject& t, VkImageLayout to);
};

namespace {
std::pair<VkPipelineStageFlags2, VkAccessFlags2> scope(VkImageLayout layout) {
    switch (layout) {
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    case VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL:
        return {VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL: return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT};
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL: return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL: return {VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR: return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
    default: return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
    }
}

void barrier(const VolkDeviceTable& vk, VkCommandBuffer cmd, VkImage image, bool depth, VkImageLayout from, VkImageLayout to) {
    auto [srcStage, srcAccess] = scope(from);
    auto [dstStage, dstAccess] = scope(to);
    if (from == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR || from == VK_IMAGE_LAYOUT_UNDEFINED)
        srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    if (to == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)
        dstStage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = srcStage;
    b.srcAccessMask = srcAccess;
    b.dstStageMask = dstStage;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {static_cast<VkImageAspectFlags>(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, 1, 0, 1};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vk.vkCmdPipelineBarrier2(cmd, &dep);
}
}

void CommandList::Impl::transition(TextureHandle h, TextureObject& t, VkImageLayout to) {
    VkImageLayout from = layoutOf(h.index, t);
    if (from == to && to != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && to != VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL)
        return;
    barrier(device->vk, cmd, t.image, isDepth(t.format), from, to);
    layouts[h.index] = to;
}

VkImageView Device::Impl::createView(VkImage image, Format format) {
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = image;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = toVk(format);
    info.subresourceRange = {static_cast<VkImageAspectFlags>(isDepth(format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    vk.vkCreateImageView(device, &info, nullptr, &view);
    return view;
}

std::optional<Error> Device::Impl::runOnce(const std::function<void(VkCommandBuffer)>& record) {
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    poolInfo.queueFamilyIndex = family;
    VkCommandPool pool;
    if (VkResult r = vk.vkCreateCommandPool(device, &poolInfo, nullptr, &pool); r != VK_SUCCESS)
        return vkError("gpu.commands", "vkCreateCommandPool", r);
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = pool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;
    VkCommandBuffer cmd;
    vk.vkAllocateCommandBuffers(device, &alloc, &cmd);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.vkBeginCommandBuffer(cmd, &begin);
    record(cmd);
    vk.vkEndCommandBuffer(cmd);
    VkCommandBufferSubmitInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cmdInfo.commandBuffer = cmd;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &cmdInfo;
    std::optional<Error> error;
    if (VkResult r = vk.vkQueueSubmit2(queue, 1, &submit, fence); r != VK_SUCCESS)
        error = vkError("gpu.submit", "vkQueueSubmit2", r);
    else if (VkResult w = vk.vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX); w != VK_SUCCESS)
        error = vkError("gpu.submit", "vkWaitForFences", w);
    vk.vkResetFences(device, 1, &fence);
    vk.vkDestroyCommandPool(device, pool, nullptr);
    return error;
}

Result<std::unique_ptr<Device>> Instance::createDevice(std::optional<std::uint32_t> index) {
    auto& vki = impl_->vki;
    auto& adapters = impl_->adapters;
    const Adapter* chosen = nullptr;
    if (index) {
        if (*index >= adapters.size())
            return Error{ErrorCode::OutOfRange, "gpu.adapter",
                         "adapter " + std::to_string(*index) + " does not exist; " + std::to_string(adapters.size()) + " found"};
        chosen = &adapters[*index];
        if (!chosen->usable()) {
            std::string why;
            for (auto& m : chosen->missing)
                why += (why.empty() ? "" : "; ") + m;
            return Error{ErrorCode::GpuFeature, "gpu.adapter", chosen->name + ": " + why};
        }
    } else {
        for (AdapterKind kind : {AdapterKind::Discrete, AdapterKind::Integrated, AdapterKind::Virtual, AdapterKind::Other, AdapterKind::Cpu})
            for (auto& a : adapters)
                if (!chosen && a.kind == kind && a.usable())
                    chosen = &a;
        if (!chosen) {
            std::string why;
            for (auto& a : adapters) {
                std::string reasons;
                for (auto& m : a.missing)
                    reasons += (reasons.empty() ? "" : ", ") + m;
                why += (why.empty() ? "" : "; ") + a.name + ": " + reasons;
            }
            return Error{ErrorCode::GpuFeature, "gpu.adapter", "no GPU meets the requirements (" + why + ")"};
        }
    }
    VkPhysicalDevice pd = impl_->physical[chosen->index];

    auto impl = std::make_unique<Device::Impl>();
    impl->instance = impl_.get();
    impl->adapter = *chosen;
    impl->physical = pd;
    std::uint32_t count = 0;
    vki.vkGetPhysicalDeviceQueueFamilyProperties(pd, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vki.vkGetPhysicalDeviceQueueFamilyProperties(pd, &count, families.data());
    for (std::uint32_t i = 0; i < count; ++i)
        if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
            impl->family = i;
            break;
        }
    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueFamilyIndex = impl->family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;

    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    v13.dynamicRendering = VK_TRUE;
    v13.synchronization2 = VK_TRUE;
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &v13};
    v12.timelineSemaphore = VK_TRUE;
    v12.bufferDeviceAddress = VK_TRUE;
    v12.descriptorIndexing = VK_TRUE;
    v12.runtimeDescriptorArray = VK_TRUE;
    v12.descriptorBindingPartiallyBound = VK_TRUE;
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12};
    std::vector<const char*> extensions;
    if (impl_->presentation)
        extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &features};
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    if (VkResult r = vki.vkCreateDevice(pd, &info, nullptr, &impl->device); r != VK_SUCCESS)
        return vkError("gpu.device", "vkCreateDevice (" + chosen->name + ")", r);
    volkLoadDeviceTable(&impl->vk, impl->device);
    impl->vk.vkGetDeviceQueue(impl->device, impl->family, 0, &impl->queue);
    VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    impl->vk.vkCreateFence(impl->device, &fenceInfo, nullptr, &impl->fence);

    VmaVulkanFunctions functions{};
    functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    functions.vkGetDeviceProcAddr = vki.vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo allocator{};
    allocator.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    allocator.vulkanApiVersion = VK_API_VERSION_1_3;
    allocator.physicalDevice = pd;
    allocator.device = impl->device;
    allocator.instance = impl_->instance;
    allocator.pVulkanFunctions = &functions;
    if (VkResult r = vmaCreateAllocator(&allocator, &impl->allocator); r != VK_SUCCESS)
        return vkError("gpu.device", "vmaCreateAllocator", r);
    return std::unique_ptr<Device>(new Device(std::move(impl)));
}

// ---------------------------------------------------------------------------------------------
Device::Device(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Device::~Device() = default;
const Adapter& Device::adapter() const noexcept { return impl_->adapter; }

Result<BufferHandle> Device::createBuffer(const BufferDesc& desc, std::span<const std::byte> initial) {
    if (desc.size == 0)
        return Error{ErrorCode::OutOfRange, "buffer.size", "buffer '" + desc.label + "' has size 0"};
    if (initial.size() > desc.size)
        return Error{ErrorCode::OutOfRange, "buffer.initial",
                     "initial data (" + std::to_string(initial.size()) + " bytes) exceeds buffer '" + desc.label + "' (" + std::to_string(desc.size) + ")"};
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = desc.size;
    if (desc.usage & Vertex) info.usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (desc.usage & Index) info.usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (desc.usage & Uniform) info.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (desc.usage & Storage) info.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if (desc.usage & TransferSource) info.usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (desc.usage & TransferDestination) info.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (desc.memory == Memory::Device && !initial.empty())
        info.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (info.usage == 0)
        return Error{ErrorCode::InvalidValue, "buffer.usage", "buffer '" + desc.label + "' has no usage"};
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    if (desc.memory == Memory::Upload)
        alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    else if (desc.memory == Memory::Readback)
        alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    BufferObject object;
    object.size = desc.size;
    object.memory = desc.memory;
    object.usage = desc.usage;
    VmaAllocationInfo allocated{};
    if (VkResult r = vmaCreateBuffer(impl_->allocator, &info, &alloc, &object.buffer, &object.allocation, &allocated); r != VK_SUCCESS)
        return vkError("buffer." + desc.label, "vmaCreateBuffer", r);
    object.mapped = allocated.pMappedData;
    if (!initial.empty()) {
        if (object.mapped) {
            std::memcpy(object.mapped, initial.data(), initial.size());
            vmaFlushAllocation(impl_->allocator, object.allocation, 0, VK_WHOLE_SIZE);
        } else {
            VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            stagingInfo.size = initial.size();
            stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            VmaAllocationCreateInfo stagingAlloc{};
            stagingAlloc.usage = VMA_MEMORY_USAGE_AUTO;
            stagingAlloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            VkBuffer staging;
            VmaAllocation stagingMemory;
            VmaAllocationInfo stagingMapped{};
            if (VkResult r = vmaCreateBuffer(impl_->allocator, &stagingInfo, &stagingAlloc, &staging, &stagingMemory, &stagingMapped); r != VK_SUCCESS) {
                impl_->release(object);
                return vkError("buffer." + desc.label, "vmaCreateBuffer (staging)", r);
            }
            std::memcpy(stagingMapped.pMappedData, initial.data(), initial.size());
            vmaFlushAllocation(impl_->allocator, stagingMemory, 0, VK_WHOLE_SIZE);
            std::scoped_lock guard(impl_->lock);
            auto error = impl_->runOnce([&](VkCommandBuffer cmd) {
                VkBufferCopy copy{0, 0, initial.size()};
                impl_->vk.vkCmdCopyBuffer(cmd, staging, object.buffer, 1, &copy);
            });
            vmaDestroyBuffer(impl_->allocator, staging, stagingMemory);
            if (error) {
                impl_->release(object);
                return *error;
            }
        }
    }
    std::scoped_lock guard(impl_->lock);
    return impl_->buffers.add<BufferHandle>(std::move(object));
}

Result<TextureHandle> Device::createTexture(const TextureDesc& desc) {
    if (desc.width == 0 || desc.height == 0 || desc.width > 16384 || desc.height > 16384)
        return Error{ErrorCode::OutOfRange, "texture.size", "texture '" + desc.label + "' must be 1..16384 pixels on each side"};
    bool depth = isDepth(desc.format);
    if (depth && (desc.usage & RenderTarget))
        return Error{ErrorCode::InvalidValue, "texture.usage", "depth texture '" + desc.label + "' cannot be a colour render target"};
    if (!depth && (desc.usage & DepthTarget))
        return Error{ErrorCode::InvalidValue, "texture.usage", "colour texture '" + desc.label + "' cannot be a depth target"};
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = toVk(desc.format);
    info.extent = {desc.width, desc.height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    if (desc.usage & RenderTarget) info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (desc.usage & DepthTarget) info.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (desc.usage & Sampled) info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (desc.usage & CopySource) info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (desc.usage & CopyDestination) info.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (info.usage == 0)
        return Error{ErrorCode::InvalidValue, "texture.usage", "texture '" + desc.label + "' has no usage"};
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    TextureObject object;
    object.format = desc.format;
    object.width = desc.width;
    object.height = desc.height;
    object.usage = desc.usage;
    if (VkResult r = vmaCreateImage(impl_->allocator, &info, &alloc, &object.image, &object.allocation, nullptr); r != VK_SUCCESS)
        return vkError("texture." + desc.label, "vmaCreateImage", r);
    object.view = impl_->createView(object.image, desc.format);
    std::scoped_lock guard(impl_->lock);
    return impl_->textures.add<TextureHandle>(std::move(object));
}

Result<PipelineHandle> Device::createPipeline(const GraphicsPipelineDesc& desc) {
    auto where = "pipeline." + (desc.label.empty() ? std::string("unnamed") : desc.label);
    if (desc.vertex.spirv.empty() || desc.fragment.spirv.empty())
        return Error{ErrorCode::InvalidValue, where, "vertex and fragment SPIR-V are required"};
    if (desc.pushConstantBytes > 128 || desc.pushConstantBytes % 4 != 0)
        return Error{ErrorCode::OutOfRange, where, "push constants must be a multiple of 4 and at most 128 bytes"};
    if (desc.colors.empty() && !desc.depth)
        return Error{ErrorCode::InvalidValue, where, "a pipeline needs at least one colour or depth format"};
    for (Format f : desc.colors)
        if (isDepth(f))
            return Error{ErrorCode::InvalidValue, where, "depth format listed as a colour target"};
    if (desc.depth && !isDepth(*desc.depth))
        return Error{ErrorCode::InvalidValue, where, "depth target has a colour format"};
    for (auto& a : desc.attributes)
        if (std::ranges::none_of(desc.bindings, [&](auto& b) { return b.binding == a.binding; }))
            return Error{ErrorCode::InvalidValue, where, "attribute " + std::to_string(a.location) + " uses undeclared binding " + std::to_string(a.binding)};

    auto& vk = impl_->vk;
    VkShaderModule modules[2]{};
    const ShaderStage* stages[2] = {&desc.vertex, &desc.fragment};
    for (int i = 0; i < 2; ++i) {
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = stages[i]->spirv.size_bytes();
        info.pCode = stages[i]->spirv.data();
        if (VkResult r = vk.vkCreateShaderModule(impl_->device, &info, nullptr, &modules[i]); r != VK_SUCCESS) {
            if (i == 1)
                vk.vkDestroyShaderModule(impl_->device, modules[0], nullptr);
            return vkError(where, "vkCreateShaderModule", r);
        }
    }
    VkPipelineShaderStageCreateInfo shaderStages[2]{};
    for (int i = 0; i < 2; ++i) {
        shaderStages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        shaderStages[i].stage = i == 0 ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
        shaderStages[i].module = modules[i];
        shaderStages[i].pName = stages[i]->entry.c_str();
    }
    std::vector<VkVertexInputBindingDescription> bindings;
    for (auto& b : desc.bindings)
        bindings.push_back({b.binding, b.stride, b.perInstance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX});
    std::vector<VkVertexInputAttributeDescription> attributes;
    for (auto& a : desc.attributes)
        attributes.push_back({a.location, a.binding, toVk(a.format), a.offset});
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = static_cast<std::uint32_t>(bindings.size());
    input.pVertexBindingDescriptions = bindings.data();
    input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
    input.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = desc.topology == Topology::Triangles ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
                      : desc.topology == Topology::TriangleStrip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                                                                 : VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = desc.cull == Cull::None ? VK_CULL_MODE_NONE : desc.cull == Cull::Back ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_FRONT_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;  // with the flipped viewport, matching the engine's y-up convention
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = desc.depth.has_value();
    depth.depthWriteEnable = desc.depth.has_value();
    depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    std::vector<VkPipelineColorBlendAttachmentState> blends(desc.colors.size());
    for (auto& b : blends) {
        b.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        b.blendEnable = desc.blend;
        b.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        b.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        b.colorBlendOp = VK_BLEND_OP_ADD;
        b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        b.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = static_cast<std::uint32_t>(blends.size());
    blend.pAttachments = blends.data();
    VkDynamicState dynamics[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamics;
    std::vector<VkFormat> colorFormats;
    for (Format f : desc.colors)
        colorFormats.push_back(toVk(f));
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = static_cast<std::uint32_t>(colorFormats.size());
    rendering.pColorAttachmentFormats = colorFormats.data();
    rendering.depthAttachmentFormat = desc.depth ? toVk(*desc.depth) : VK_FORMAT_UNDEFINED;

    PipelineObject object;
    object.pushConstantBytes = desc.pushConstantBytes;
    object.colors = desc.colors;
    object.depth = desc.depth;
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, desc.pushConstantBytes};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.pushConstantRangeCount = desc.pushConstantBytes ? 1u : 0u;
    layoutInfo.pPushConstantRanges = &range;
    VkResult r = vk.vkCreatePipelineLayout(impl_->device, &layoutInfo, nullptr, &object.layout);
    if (r == VK_SUCCESS) {
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rendering};
        info.stageCount = 2;
        info.pStages = shaderStages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &multisample;
        info.pDepthStencilState = &depth;
        info.pColorBlendState = &blend;
        info.pDynamicState = &dynamic;
        info.layout = object.layout;
        r = vk.vkCreateGraphicsPipelines(impl_->device, VK_NULL_HANDLE, 1, &info, nullptr, &object.pipeline);
    }
    vk.vkDestroyShaderModule(impl_->device, modules[0], nullptr);
    vk.vkDestroyShaderModule(impl_->device, modules[1], nullptr);
    if (r != VK_SUCCESS) {
        impl_->release(object);
        return vkError(where, "vkCreateGraphicsPipelines", r);
    }
    std::scoped_lock guard(impl_->lock);
    return impl_->pipelines.add<PipelineHandle>(std::move(object));
}

namespace {
template<class H, class T>
std::optional<Error> destroyIn(Device::Impl& d, Pool<T>& pool, H h, const char* what) {
    std::optional<T> object;
    {
        std::scoped_lock guard(d.lock);
        object = pool.take(h);
    }
    if (!object)
        return Error{ErrorCode::StaleHandle, what, std::string(what) + " handle is stale, foreign or already destroyed"};
    // G01 submissions complete before returning, so nothing is in flight here. G02 defers this.
    d.release(*object);
    return std::nullopt;
}
}

std::optional<Error> Device::destroy(BufferHandle h) { return destroyIn(*impl_, impl_->buffers, h, "buffer"); }
std::optional<Error> Device::destroy(PipelineHandle h) { return destroyIn(*impl_, impl_->pipelines, h, "pipeline"); }
std::optional<Error> Device::destroy(TextureHandle h) {
    {
        std::scoped_lock guard(impl_->lock);
        if (auto* t = impl_->textures.get(h); t && !t->allocation)
            return Error{ErrorCode::InvalidValue, "texture", "swapchain images belong to their swapchain"};
    }
    return destroyIn(*impl_, impl_->textures, h, "texture");
}

std::optional<Error> Device::write(BufferHandle h, std::span<const std::byte> bytes, std::uint64_t offset) {
    std::scoped_lock guard(impl_->lock);
    BufferObject* b = impl_->buffers.get(h);
    if (!b)
        return Error{ErrorCode::StaleHandle, "buffer", "buffer handle is stale, foreign or already destroyed"};
    if (b->memory != Memory::Upload || !b->mapped)
        return Error{ErrorCode::InvalidValue, "buffer", "only Upload buffers can be written directly"};
    if (offset > b->size || bytes.size() > b->size - offset)
        return Error{ErrorCode::OutOfRange, "buffer",
                     "write of " + std::to_string(bytes.size()) + " bytes at " + std::to_string(offset) + " exceeds " + std::to_string(b->size)};
    std::memcpy(static_cast<std::byte*>(b->mapped) + offset, bytes.data(), bytes.size());
    vmaFlushAllocation(impl_->allocator, b->allocation, offset, bytes.size());
    return std::nullopt;
}

// ---------------------------------------------------------------------------------------------
CommandList::CommandList(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
CommandList::CommandList(CommandList&&) noexcept = default;
CommandList& CommandList::operator=(CommandList&&) noexcept = default;
CommandList::~CommandList() = default;

CommandList Device::commands() {
    auto impl = std::make_unique<CommandList::Impl>();
    impl->device = impl_.get();
    auto& vk = impl_->vk;
    {
        std::scoped_lock guard(impl_->idleLock);
        if (!impl_->idle.empty()) {
            std::tie(impl->pool, impl->cmd) = impl_->idle.back();
            impl_->idle.pop_back();
        }
    }
    if (impl->pool) {
        vk.vkResetCommandPool(impl_->device, impl->pool, 0);
    } else {
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        poolInfo.queueFamilyIndex = impl_->family;
        if (VkResult r = vk.vkCreateCommandPool(impl_->device, &poolInfo, nullptr, &impl->pool); r != VK_SUCCESS) {
            impl->pool = VK_NULL_HANDLE;
            impl->fail(vkError("gpu.commands", "vkCreateCommandPool", r));
            return CommandList(std::move(impl));
        }
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool = impl->pool;
        alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc.commandBufferCount = 1;
        vk.vkAllocateCommandBuffers(impl_->device, &alloc, &impl->cmd);
    }
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.vkBeginCommandBuffer(impl->cmd, &begin);
    return CommandList(std::move(impl));
}

void CommandList::beginPass(const RenderPass& pass) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.pass", "beginPass inside an open pass"});
    if (pass.colors.empty() && !pass.depth)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.pass", "a pass needs a colour or depth target"});
    std::scoped_lock guard(s.device->lock);
    std::vector<VkRenderingAttachmentInfo> colors;
    s.passColors.clear();
    s.passDepth.reset();
    std::uint32_t width = 0, height = 0;
    auto size = [&](const TextureObject& t) -> bool {
        if (width == 0) {
            width = t.width;
            height = t.height;
            return true;
        }
        return t.width == width && t.height == height;
    };
    for (std::size_t i = 0; i < pass.colors.size(); ++i) {
        auto& target = pass.colors[i];
        TextureObject* t = s.device->textures.get(target.texture);
        if (!t)
            return s.fail(Error{ErrorCode::StaleHandle, "commands.pass.color" + std::to_string(i), "colour target handle is stale or destroyed"});
        if (!(t->usage & RenderTarget))
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pass.color" + std::to_string(i), "texture is not a render target"});
        if (!size(*t))
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pass.color" + std::to_string(i), "targets differ in size"});
        s.transition(target.texture, *t, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = t->view;
        a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        a.loadOp = target.clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (target.clear)
            std::memcpy(a.clearValue.color.float32, target.clear->data(), sizeof(float) * 4);
        colors.push_back(a);
        s.passColors.push_back(t->format);
    }
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    if (pass.depth) {
        TextureObject* t = s.device->textures.get(pass.depth->texture);
        if (!t)
            return s.fail(Error{ErrorCode::StaleHandle, "commands.pass.depth", "depth target handle is stale or destroyed"});
        if (!(t->usage & DepthTarget))
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pass.depth", "texture is not a depth target"});
        if (!size(*t))
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pass.depth", "targets differ in size"});
        s.transition(pass.depth->texture, *t, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        depth.imageView = t->view;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth.loadOp = pass.depth->clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil.depth = pass.depth->clear.value_or(1.0f);
        s.passDepth = t->format;
    }
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = {{0, 0}, {width, height}};
    info.layerCount = 1;
    info.colorAttachmentCount = static_cast<std::uint32_t>(colors.size());
    info.pColorAttachments = colors.data();
    info.pDepthAttachment = pass.depth ? &depth : nullptr;
    auto& vk = s.device->vk;
    vk.vkCmdBeginRendering(s.cmd, &info);
    // Flip y so that +y is up in clip space, as in the engine's other back ends.
    VkViewport viewport{0, static_cast<float>(height), static_cast<float>(width), -static_cast<float>(height), 0.0f, 1.0f};
    VkRect2D scissor{{0, 0}, {width, height}};
    vk.vkCmdSetViewport(s.cmd, 0, 1, &viewport);
    vk.vkCmdSetScissor(s.cmd, 0, 1, &scissor);
    s.inPass = true;
    s.pipeline = nullptr;
    s.passWidth = width;
    s.passHeight = height;
}

void CommandList::endPass() {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.pass", "endPass without beginPass"});
    s.device->vk.vkCmdEndRendering(s.cmd);
    s.inPass = false;
}

void CommandList::setPipeline(PipelineHandle h) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.pipeline", "setPipeline outside a pass"});
    std::scoped_lock guard(s.device->lock);
    PipelineObject* p = s.device->pipelines.get(h);
    if (!p)
        return s.fail(Error{ErrorCode::StaleHandle, "commands.pipeline", "pipeline handle is stale or destroyed"});
    if (p->colors != s.passColors || p->depth != s.passDepth)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.pipeline", "pipeline target formats do not match the pass"});
    s.device->vk.vkCmdBindPipeline(s.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->pipeline);
    s.pipeline = p;
}

void CommandList::setVertexBuffer(std::uint32_t binding, BufferHandle h, std::uint64_t offset) {
    auto& s = *impl_;
    if (s.error)
        return;
    std::scoped_lock guard(s.device->lock);
    BufferObject* b = s.device->buffers.get(h);
    if (!b)
        return s.fail(Error{ErrorCode::StaleHandle, "commands.vertex" + std::to_string(binding), "vertex buffer handle is stale or destroyed"});
    if (!(b->usage & Vertex) || offset >= b->size)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.vertex" + std::to_string(binding), "buffer is not a vertex buffer or the offset is past its end"});
    VkDeviceSize o = offset;
    s.device->vk.vkCmdBindVertexBuffers(s.cmd, binding, 1, &b->buffer, &o);
}

void CommandList::setIndexBuffer(BufferHandle h, std::uint64_t offset, bool wide) {
    auto& s = *impl_;
    if (s.error)
        return;
    std::scoped_lock guard(s.device->lock);
    BufferObject* b = s.device->buffers.get(h);
    if (!b)
        return s.fail(Error{ErrorCode::StaleHandle, "commands.index", "index buffer handle is stale or destroyed"});
    if (!(b->usage & Index) || offset >= b->size)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.index", "buffer is not an index buffer or the offset is past its end"});
    s.device->vk.vkCmdBindIndexBuffer(s.cmd, b->buffer, offset, wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
}

void CommandList::pushConstants(std::span<const std::byte> bytes, std::uint32_t offset) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.pipeline)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.constants", "pushConstants before setPipeline"});
    if (offset % 4 || bytes.size() % 4 || offset + bytes.size() > s.pipeline->pushConstantBytes)
        return s.fail(Error{ErrorCode::OutOfRange, "commands.constants",
                            "push constants [" + std::to_string(offset) + ", " + std::to_string(offset + bytes.size()) +
                                ") exceed the pipeline's " + std::to_string(s.pipeline->pushConstantBytes) + " bytes or are not 4-byte aligned"});
    s.device->vk.vkCmdPushConstants(s.cmd, s.pipeline->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, offset,
                                    static_cast<std::uint32_t>(bytes.size()), bytes.data());
}

void CommandList::draw(std::uint32_t vertices, std::uint32_t instances, std::uint32_t firstVertex, std::uint32_t firstInstance) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.pipeline)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.draw", "draw without a pipeline inside a pass"});
    s.device->vk.vkCmdDraw(s.cmd, vertices, instances, firstVertex, firstInstance);
}

void CommandList::drawIndexed(std::uint32_t indices, std::uint32_t instances, std::uint32_t firstIndex, std::int32_t vertexOffset,
                              std::uint32_t firstInstance) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.pipeline)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.draw", "drawIndexed without a pipeline inside a pass"});
    s.device->vk.vkCmdDrawIndexed(s.cmd, indices, instances, firstIndex, vertexOffset, firstInstance);
}

namespace {
// Ends recording, submits, waits and commits the list's final image layouts.
std::optional<Error> execute(Device::Impl& d, CommandList::Impl& s, std::span<const VkSemaphoreSubmitInfo> waits,
                             std::span<const VkSemaphoreSubmitInfo> signals, VkFence fence, bool wait) {
    if (s.error)
        return s.error;
    if (s.inPass)
        return Error{ErrorCode::InvalidValue, "commands.pass", "submitted with an open pass; call endPass"};
    if (VkResult r = d.vk.vkEndCommandBuffer(s.cmd); r != VK_SUCCESS)
        return vkError("gpu.commands", "vkEndCommandBuffer", r);
    VkCommandBufferSubmitInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cmdInfo.commandBuffer = s.cmd;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.waitSemaphoreInfoCount = static_cast<std::uint32_t>(waits.size());
    submit.pWaitSemaphoreInfos = waits.data();
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &cmdInfo;
    submit.signalSemaphoreInfoCount = static_cast<std::uint32_t>(signals.size());
    submit.pSignalSemaphoreInfos = signals.data();
    std::scoped_lock guard(d.lock);
    if (VkResult r = d.vk.vkQueueSubmit2(d.queue, 1, &submit, fence); r != VK_SUCCESS)
        return vkError("gpu.submit", "vkQueueSubmit2", r);
    if (wait) {
        VkResult r = d.vk.vkWaitForFences(d.device, 1, &fence, VK_TRUE, UINT64_MAX);
        d.vk.vkResetFences(d.device, 1, &fence);
        if (r != VK_SUCCESS)
            return vkError("gpu.submit", "vkWaitForFences", r);
    }
    for (auto& [index, layout] : s.layouts)
        if (index < d.textures.slots.size() && d.textures.slots[index].live)
            d.textures.slots[index].value.layout = layout;
    return std::nullopt;
}
}

std::optional<Error> Device::submit(CommandList&& list) {
    HANIYA_ZONE("gpu.submit");
    auto owned = std::move(list.impl_);
    if (!owned)
        return Error{ErrorCode::InvalidValue, "commands", "command list was already submitted"};
    if (owned->device != impl_.get())
        return Error{ErrorCode::ForeignHandle, "commands", "command list belongs to another device"};
    return execute(*impl_, *owned, {}, {}, impl_->fence, true);
}

Result<std::vector<std::uint8_t>> Device::read(TextureHandle h) {
    TextureObject texture;
    {
        std::scoped_lock guard(impl_->lock);
        TextureObject* t = impl_->textures.get(h);
        if (!t)
            return Error{ErrorCode::StaleHandle, "texture", "texture handle is stale, foreign or already destroyed"};
        if (!(t->usage & CopySource))
            return Error{ErrorCode::InvalidValue, "texture", "texture was not created with CopySource usage"};
        if (t->format == Format::RGBA16Float || isDepth(t->format))
            return Error{ErrorCode::Unsupported, "texture", std::string("read does not support ") + formatName(t->format) + " in G01"};
        texture = *t;
    }
    std::uint64_t bytes = std::uint64_t{texture.width} * texture.height * 4;
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = bytes;
    info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer buffer;
    VmaAllocation memory;
    VmaAllocationInfo mapped{};
    if (VkResult r = vmaCreateBuffer(impl_->allocator, &info, &alloc, &buffer, &memory, &mapped); r != VK_SUCCESS)
        return vkError("texture", "vmaCreateBuffer (readback)", r);
    std::optional<Error> error;
    {
        std::scoped_lock guard(impl_->lock);
        error = impl_->runOnce([&](VkCommandBuffer cmd) {
            barrier(impl_->vk, cmd, texture.image, false, texture.layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy copy{};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {texture.width, texture.height, 1};
            impl_->vk.vkCmdCopyImageToBuffer(cmd, texture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &copy);
        });
        if (!error)
            if (TextureObject* t = impl_->textures.get(h))
                t->layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    }
    if (error) {
        vmaDestroyBuffer(impl_->allocator, buffer, memory);
        return *error;
    }
    vmaInvalidateAllocation(impl_->allocator, memory, 0, VK_WHOLE_SIZE);
    std::vector<std::uint8_t> pixels(bytes);
    std::memcpy(pixels.data(), mapped.pMappedData, bytes);
    vmaDestroyBuffer(impl_->allocator, buffer, memory);
    if (texture.format == Format::BGRA8Unorm || texture.format == Format::BGRA8Srgb)
        for (std::size_t i = 0; i < pixels.size(); i += 4)
            std::swap(pixels[i], pixels[i + 2]);
    return pixels;
}

// ---------------------------------------------------------------------------------------------
struct Swapchain::Impl {
    Device::Impl* device = nullptr;
    platform::Window* window = nullptr;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    bool vsync = true;
    Format format = Format::BGRA8Unorm;
    VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    std::uint32_t width = 0, height = 0;
    std::vector<TextureHandle> images;
    std::vector<VkSemaphore> finished;  // one per image: presentation waits on it
    static constexpr std::uint32_t frames = 2;
    VkSemaphore acquired[frames]{};
    VkFence inFlight[frames]{};
    std::unique_ptr<CommandList::Impl> lists[frames];
    std::uint32_t frame = 0;
    std::optional<std::uint32_t> current;
    bool stale = false;

    std::optional<Error> build();
    void destroyImages();
    ~Impl();
};

void Swapchain::Impl::destroyImages() {
    auto& d = *device;
    for (auto h : images)
        if (auto object = d.textures.take(h)) {
            d.vk.vkDestroyImageView(d.device, object->view, nullptr);
        }
    images.clear();
    for (auto s : finished)
        d.vk.vkDestroySemaphore(d.device, s, nullptr);
    finished.clear();
}

std::optional<Error> Swapchain::Impl::build() {
    auto& d = *device;
    auto& vki = d.instance->vki;
    d.vk.vkDeviceWaitIdle(d.device);
    VkSurfaceCapabilitiesKHR caps;
    if (VkResult r = vki.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(d.physical, surface, &caps); r != VK_SUCCESS)
        return vkError("swapchain", "vkGetPhysicalDeviceSurfaceCapabilitiesKHR", r);
    width = caps.currentExtent.width != UINT32_MAX ? caps.currentExtent.width : window->pixelWidth();
    height = caps.currentExtent.height != UINT32_MAX ? caps.currentExtent.height : window->pixelHeight();
    width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
    height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
    if (width == 0 || height == 0)
        return std::nullopt;  // minimised; acquire reports an empty frame
    std::uint32_t count = 0;
    vki.vkGetPhysicalDeviceSurfacePresentModesKHR(d.physical, surface, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vki.vkGetPhysicalDeviceSurfacePresentModesKHR(d.physical, surface, &count, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync)
        for (VkPresentModeKHR m : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::ranges::find(modes, m) != modes.end()) {
                mode = m;
                break;
            }
    std::uint32_t imageCount = std::max(caps.minImageCount + 1, 3u);
    if (caps.maxImageCount)
        imageCount = std::min(imageCount, caps.maxImageCount);
    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = surface;
    info.minImageCount = imageCount;
    info.imageFormat = toVk(format);
    info.imageColorSpace = colorSpace;
    info.imageExtent = {width, height};
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = mode;
    info.clipped = VK_TRUE;
    info.oldSwapchain = swapchain;
    VkSwapchainKHR created;
    if (VkResult r = d.vk.vkCreateSwapchainKHR(d.device, &info, nullptr, &created); r != VK_SUCCESS)
        return vkError("swapchain", "vkCreateSwapchainKHR", r);
    std::scoped_lock guard(d.lock);
    destroyImages();
    if (swapchain)
        d.vk.vkDestroySwapchainKHR(d.device, swapchain, nullptr);
    swapchain = created;
    d.vk.vkGetSwapchainImagesKHR(d.device, swapchain, &count, nullptr);
    std::vector<VkImage> vkImages(count);
    d.vk.vkGetSwapchainImagesKHR(d.device, swapchain, &count, vkImages.data());
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (VkImage image : vkImages) {
        TextureObject t;
        t.image = image;
        t.view = d.createView(image, format);
        t.format = format;
        t.width = width;
        t.height = height;
        t.usage = RenderTarget | CopySource;
        images.push_back(d.textures.add<TextureHandle>(std::move(t)));
        VkSemaphore s;
        d.vk.vkCreateSemaphore(d.device, &semaphore, nullptr, &s);
        finished.push_back(s);
    }
    stale = false;
    return std::nullopt;
}

Swapchain::Impl::~Impl() {
    if (!device)
        return;
    auto& d = *device;
    auto& vki = d.instance->vki;
    d.vk.vkDeviceWaitIdle(d.device);
    for (auto& l : lists)
        l.reset();
    {
        std::scoped_lock guard(d.lock);
        destroyImages();
    }
    for (std::uint32_t i = 0; i < frames; ++i) {
        if (acquired[i]) d.vk.vkDestroySemaphore(d.device, acquired[i], nullptr);
        if (inFlight[i]) d.vk.vkDestroyFence(d.device, inFlight[i], nullptr);
    }
    if (swapchain)
        d.vk.vkDestroySwapchainKHR(d.device, swapchain, nullptr);
    if (surface)
        vki.vkDestroySurfaceKHR(d.instance->instance, surface, nullptr);
}

Result<std::unique_ptr<Swapchain>> Device::createSwapchain(platform::Window& window, bool vsync) {
    if (!impl_->instance->presentation)
        return Error{ErrorCode::InvalidValue, "swapchain", "the instance was created without presentation"};
    auto& vki = impl_->instance->vki;
    auto impl = std::make_unique<Swapchain::Impl>();
    impl->device = impl_.get();
    impl->window = &window;
    impl->vsync = vsync;
    if (!SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(window.native()), impl_->instance->instance, nullptr, &impl->surface))
        return Error{ErrorCode::GpuUnavailable, "swapchain", std::string("SDL_Vulkan_CreateSurface: ") + SDL_GetError()};
    VkBool32 supported = VK_FALSE;
    vki.vkGetPhysicalDeviceSurfaceSupportKHR(impl_->physical, impl_->family, impl->surface, &supported);
    if (!supported)
        return Error{ErrorCode::GpuFeature, "swapchain", impl_->adapter.name + " cannot present to this window"};
    std::uint32_t count = 0;
    vki.vkGetPhysicalDeviceSurfaceFormatsKHR(impl_->physical, impl->surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vki.vkGetPhysicalDeviceSurfaceFormatsKHR(impl_->physical, impl->surface, &count, formats.data());
    bool found = false;
    for (VkFormat want : {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM})
        for (auto& f : formats)
            if (!found && f.format == want && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                impl->format = *fromVk(want);
                impl->colorSpace = f.colorSpace;
                found = true;
            }
    if (!found)
        return Error{ErrorCode::GpuFeature, "swapchain", "the surface offers no 8-bit sRGB format"};
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (std::uint32_t i = 0; i < Swapchain::Impl::frames; ++i) {
        impl_->vk.vkCreateSemaphore(impl_->device, &semaphore, nullptr, &impl->acquired[i]);
        impl_->vk.vkCreateFence(impl_->device, &fence, nullptr, &impl->inFlight[i]);
    }
    if (auto error = impl->build())
        return *error;
    return std::unique_ptr<Swapchain>(new Swapchain(std::move(impl)));
}

Swapchain::Swapchain(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Swapchain::~Swapchain() = default;
Format Swapchain::format() const noexcept { return impl_->format; }
std::uint32_t Swapchain::width() const noexcept { return impl_->width; }
std::uint32_t Swapchain::height() const noexcept { return impl_->height; }

Result<TextureHandle> Swapchain::acquire() {
    auto& s = *impl_;
    auto& d = *s.device;
    if (s.current)
        return Error{ErrorCode::InvalidValue, "swapchain", "acquire called twice without present"};
    std::uint32_t w = s.window->pixelWidth(), h = s.window->pixelHeight();
    if (s.window->minimized() || w == 0 || h == 0)
        return TextureHandle{};
    if (s.stale || s.images.empty() || w != s.width || h != s.height)
        if (auto error = s.build())
            return *error;
    if (s.images.empty())
        return TextureHandle{};
    d.vk.vkWaitForFences(d.device, 1, &s.inFlight[s.frame], VK_TRUE, UINT64_MAX);
    s.lists[s.frame].reset();
    std::uint32_t index = 0;
    VkResult r = d.vk.vkAcquireNextImageKHR(d.device, s.swapchain, UINT64_MAX, s.acquired[s.frame], VK_NULL_HANDLE, &index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        s.stale = true;
        return TextureHandle{};
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
        return vkError("swapchain", "vkAcquireNextImageKHR", r);
    if (r == VK_SUBOPTIMAL_KHR)
        s.stale = true;
    s.current = index;
    // The previous contents are discarded: the frame starts from UNDEFINED.
    std::scoped_lock guard(d.lock);
    if (TextureObject* t = d.textures.get(s.images[index]))
        t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return s.images[index];
}

std::optional<Error> Swapchain::present(CommandList&& list) {
    HANIYA_ZONE("gpu.present");
    auto& s = *impl_;
    auto& d = *s.device;
    auto owned = std::move(list.impl_);
    if (!owned)
        return Error{ErrorCode::InvalidValue, "swapchain", "command list was already submitted"};
    if (!s.current)
        return Error{ErrorCode::InvalidValue, "swapchain", "present without a successful acquire"};
    std::uint32_t index = *s.current;
    s.current.reset();
    if (!owned->error && !owned->inPass) {
        std::scoped_lock guard(d.lock);
        if (TextureObject* t = d.textures.get(s.images[index]))
            owned->transition(s.images[index], *t, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    wait.semaphore = s.acquired[s.frame];
    wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    signal.semaphore = s.finished[index];
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    d.vk.vkResetFences(d.device, 1, &s.inFlight[s.frame]);
    if (auto error = execute(d, *owned, {&wait, 1}, {&signal, 1}, s.inFlight[s.frame], false)) {
        // Keep the frame slot usable: signal its fence with an empty submission that consumes the
        // acquire semaphore, so the next acquire neither deadlocks nor reuses a pending semaphore.
        VkSubmitInfo2 empty{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        empty.waitSemaphoreInfoCount = 1;
        empty.pWaitSemaphoreInfos = &wait;
        std::scoped_lock guard(d.lock);
        d.vk.vkQueueSubmit2(d.queue, 1, &empty, s.inFlight[s.frame]);
        s.stale = true;
        return error;
    }
    s.lists[s.frame] = std::move(owned);
    VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &s.finished[index];
    info.swapchainCount = 1;
    info.pSwapchains = &s.swapchain;
    info.pImageIndices = &index;
    VkResult r;
    {
        std::scoped_lock guard(d.lock);
        r = d.vk.vkQueuePresentKHR(d.queue, &info);
    }
    s.frame = (s.frame + 1) % Swapchain::Impl::frames;
    HANIYA_FRAME();
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
        s.stale = true;
        return std::nullopt;
    }
    if (r != VK_SUCCESS)
        return vkError("swapchain", "vkQueuePresentKHR", r);
    return std::nullopt;
}
}
