// Vulkan instance, adapter description and selection for haniya_gpu, plus shared helpers.
#include "Internal.hpp"

#include <haniya/platform/Window.hpp>

#include <algorithm>
#include <cstring>

#if defined(_WIN32)
extern "C" __declspec(dllimport) void* __stdcall LoadLibraryA(const char*);
extern "C" __declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
#else
#include <dlfcn.h>
#endif

namespace haniya::gpu {
namespace detail {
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
    case VK_ERROR_FRAGMENTED_POOL: return "VK_ERROR_FRAGMENTED_POOL";
    case VK_ERROR_OUT_OF_POOL_MEMORY: return "VK_ERROR_OUT_OF_POOL_MEMORY";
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
    case Format::R8Unorm: return VK_FORMAT_R8_UNORM;
    case Format::R32Uint: return VK_FORMAT_R32_UINT;
    case Format::R32Float: return VK_FORMAT_R32_SFLOAT;
    case Format::RGBA32Float: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case Format::RG8Unorm: return VK_FORMAT_R8G8_UNORM;
    case Format::R16Float: return VK_FORMAT_R16_SFLOAT;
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
    case VK_FORMAT_R8_UNORM: return Format::R8Unorm;
    case VK_FORMAT_R32_UINT: return Format::R32Uint;
    case VK_FORMAT_R32_SFLOAT: return Format::R32Float;
    case VK_FORMAT_R32G32B32A32_SFLOAT: return Format::RGBA32Float;
    case VK_FORMAT_R8G8_UNORM: return Format::RG8Unorm;
    case VK_FORMAT_R16_SFLOAT: return Format::R16Float;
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
    case VertexFormat::Half: return VK_FORMAT_R16_SFLOAT;
    case VertexFormat::Half2: return VK_FORMAT_R16G16_SFLOAT;
    case VertexFormat::Half4: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case VertexFormat::UByteNorm: return VK_FORMAT_R8_UNORM;
    case VertexFormat::UByte2Norm: return VK_FORMAT_R8G8_UNORM;
    case VertexFormat::UShort: return VK_FORMAT_R16_UINT;
    case VertexFormat::UShort2: return VK_FORMAT_R16G16_UINT;
    case VertexFormat::UShort4: return VK_FORMAT_R16G16B16A16_UINT;
    case VertexFormat::UInt: return VK_FORMAT_R32_UINT;
    case VertexFormat::UInt2: return VK_FORMAT_R32G32_UINT;
    case VertexFormat::UInt3: return VK_FORMAT_R32G32B32_UINT;
    case VertexFormat::UInt4: return VK_FORMAT_R32G32B32A32_UINT;
    }
    return VK_FORMAT_UNDEFINED;
}

bool hasExtension(const std::vector<VkExtensionProperties>& list, const char* name) {
    return std::ranges::any_of(list, [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
}

const char* kindText(Kind k) {
    switch (k) {
    case Kind::Buffer: return "buffer";
    case Kind::Texture: return "texture";
    case Kind::Pipeline: return "pipeline";
    case Kind::Sampler: return "sampler";
    }
    return "object";
}

Result<std::unique_ptr<Device>> makeDevice(Instance::Impl& instance, const Adapter& adapter, const DeviceOptions& options);
}

using namespace detail;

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
    case Format::R8Unorm: return "r8";
    case Format::R32Uint: return "r32u";
    case Format::R32Float: return "r32f";
    case Format::RGBA32Float: return "rgba32f";
    case Format::RG8Unorm: return "rg8";
    case Format::R16Float: return "r16f";
    }
    return "unknown";
}

std::uint32_t bytesPerPixel(Format f) noexcept {
    switch (f) {
    case Format::R8Unorm: return 1;
    case Format::RG8Unorm:
    case Format::R16Float: return 2;
    case Format::RGBA16Float: return 8;
    case Format::RGBA32Float: return 16;
    default: return 4;
    }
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

const char* queueName(Queue q) noexcept {
    switch (q) {
    case Queue::Graphics: return "graphics";
    case Queue::Compute: return "compute";
    case Queue::Transfer: return "transfer";
    }
    return "graphics";
}

Instance::Impl::~Impl() {
    if (messenger)
        vki.vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
    if (instance)
        vki.vkDestroyInstance(instance, nullptr);
}

namespace {
std::string missingText(const char* what) { return std::string("missing ") + what; }

VKAPI_ATTR VkBool32 VKAPI_CALL onMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT type,
                                         const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    auto* impl = static_cast<Instance::Impl*>(user);
    std::scoped_lock guard(impl->lock);
    bool error = severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    // Messages of the general type alone come from the loader (unreadable manifests of other
    // software's layers and the like), not from validating this program.
    bool general = !(type & (VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT));
    const char* kind = general ? "note: " : error ? "error: " : "warning: ";
    (general ? impl->diagnostics.notes : error ? impl->diagnostics.errors : impl->diagnostics.warnings)++;
    if (impl->diagnostics.messages.size() < 64)
        impl->diagnostics.messages.push_back(kind + std::string(data && data->pMessage ? data->pMessage : ""));
    return VK_FALSE;
}

std::optional<std::uint32_t> findFamily(const std::vector<VkQueueFamilyProperties>& families, VkQueueFlags want, VkQueueFlags avoid) {
    for (std::uint32_t i = 0; i < families.size(); ++i)
        if ((families[i].queueFlags & want) == want && !(families[i].queueFlags & avoid) && families[i].queueCount > 0)
            return i;
    return std::nullopt;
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
    a.maxTextureSize = props.properties.limits.maxImageDimension2D;
    a.maxCubeSize = props.properties.limits.maxImageDimensionCube;
    a.maxTextureLayers = props.properties.limits.maxImageArrayLayers;
    // VkSampleCountFlags uses the count itself as its bit.
    a.sampleCounts = props.properties.limits.framebufferColorSampleCounts & props.properties.limits.framebufferDepthSampleCounts;
    VkPhysicalDeviceFeatures basic{};
    vki.vkGetPhysicalDeviceFeatures(pd, &basic);
    a.maxPointSize = basic.largePoints ? props.properties.limits.pointSizeRange[1] : 1.0f;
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

    vki.vkGetPhysicalDeviceQueueFamilyProperties(pd, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vki.vkGetPhysicalDeviceQueueFamilyProperties(pd, &count, families.data());
    if (auto t = findFamily(families, VK_QUEUE_TRANSFER_BIT, VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
        // Uploads copy whole rows at arbitrary offsets; families with coarser granularity are not used.
        auto g = families[*t].minImageTransferGranularity;
        a.dedicatedTransfer = g.width == 1 && g.height == 1 && g.depth == 1;
    }
    a.dedicatedCompute = findFamily(families, VK_QUEUE_COMPUTE_BIT, VK_QUEUE_GRAPHICS_BIT).has_value();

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
    a.drawIndirectCount = v12.drawIndirectCount;
    if (!v12.bufferDeviceAddress) a.missing.push_back(missingText("bufferDeviceAddress"));
    if (!v12.descriptorIndexing || !v12.runtimeDescriptorArray || !v12.descriptorBindingPartiallyBound ||
        !v12.descriptorBindingSampledImageUpdateAfterBind || !v12.descriptorBindingStorageBufferUpdateAfterBind ||
        !v12.descriptorBindingUpdateUnusedWhilePending)
        a.missing.push_back(missingText("update-after-bind descriptor indexing"));
    if (need.features.meshShader && !a.features.meshShader) a.missing.push_back(missingText("VK_EXT_mesh_shader"));
    if (need.features.rayTracing && !a.features.rayTracing) a.missing.push_back(missingText("ray tracing pipeline"));
    if (need.features.descriptorHeap && !a.features.descriptorHeap) a.missing.push_back(missingText("VK_EXT_descriptor_heap"));
    if (need.features.deviceGeneratedCommands && !a.features.deviceGeneratedCommands)
        a.missing.push_back(missingText("VK_EXT_device_generated_commands"));
    if (presentation && !hasExtension(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
        a.missing.push_back(missingText(VK_KHR_SWAPCHAIN_EXTENSION_NAME));
    if (!findFamily(families, VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT, 0))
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
    if (options.presentation) {
        if (auto error = platform::loadVulkan(options.loader))
            return *error;
    }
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
    impl->gipa = vkGetInstanceProcAddr;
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
            return Error{ErrorCode::GpuUnavailable, "gpu.surface", "SDL reported no Vulkan surface extensions"};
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

Result<std::unique_ptr<Device>> Instance::createDevice(std::optional<std::uint32_t> index) {
    DeviceOptions options;
    options.adapter = index;
    return createDevice(options);
}

Result<std::unique_ptr<Device>> Instance::createDevice(const DeviceOptions& options) {
    auto& adapters = impl_->adapters;
    const Adapter* chosen = nullptr;
    if (options.adapter) {
        std::uint32_t index = *options.adapter;
        if (index >= adapters.size())
            return Error{ErrorCode::OutOfRange, "gpu.adapter",
                         "adapter " + std::to_string(index) + " does not exist; " + std::to_string(adapters.size()) + " found"};
        chosen = &adapters[index];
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
    if (options.uploadRing < (1u << 20) || options.uploadRing > (1ull << 32))
        return Error{ErrorCode::OutOfRange, "gpu.uploadRing", "the upload ring must be between 1 MiB and 4 GiB"};
    return makeDevice(*impl_, *chosen, options);
}
// "1, 2, 4 or 8"
std::string sampleCountText(std::uint32_t mask) {
    std::string text;
    for (std::uint32_t bit = 1; bit <= mask; bit <<= 1)
        if (mask & bit)
            text += (text.empty() ? "" : (mask >> 1) < bit ? " or " : ", ") + std::to_string(bit);
    return text;
}
}
