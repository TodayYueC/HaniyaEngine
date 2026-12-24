// Device creation, the bindless table, the pipeline cache and deferred release of haniya_gpu's Vulkan back end.
#include "Internal.hpp"

#include <algorithm>
#include <chrono>
#include <bit>
#include <cmath>
#include <cstring>

namespace haniya::gpu {
namespace detail {
Result<std::unique_ptr<Device>> makeDevice(Instance::Impl& instance, const Adapter& adapter, const DeviceOptions& options);

std::pair<VkPipelineStageFlags2, VkAccessFlags2> scope(VkImageLayout layout) {
    switch (layout) {
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    case VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL:
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
        return {VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    case VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL:  // depth resolve targets: written as colour output, whatever the aspect
        return {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL: return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT};
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL: return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        return {VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
    case VK_IMAGE_LAYOUT_GENERAL:
        return {VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT};
    default: return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
    }
}

void imageBarrier(const VolkDeviceTable& vk, VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspects, VkImageLayout from, VkImageLayout to,
                  bool conservative) {
    auto [srcStage, srcAccess] = scope(from);
    auto [dstStage, dstAccess] = scope(to);
    if (conservative) {
        // Between submissions the previous user is unknown: wait for everything before.
        srcStage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        srcAccess = VK_ACCESS_2_MEMORY_WRITE_BIT;
    }
    if (from == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR || from == VK_IMAGE_LAYOUT_UNDEFINED) {
        srcStage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        srcAccess = VK_ACCESS_2_NONE;
    }
    if (to == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
        dstStage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        dstAccess = VK_ACCESS_2_NONE;
    }
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = srcStage;
    b.srcAccessMask = srcAccess;
    b.dstStageMask = dstStage;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {aspects, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vk.vkCmdPipelineBarrier2(cmd, &dep);
}

void memoryBarrier(const VolkDeviceTable& vk, VkCommandBuffer cmd) {
    VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.memoryBarrierCount = 1;
    dep.pMemoryBarriers = &b;
    vk.vkCmdPipelineBarrier2(cmd, &dep);
}

static_assert(static_cast<int>(CompareOp::Never) == VK_COMPARE_OP_NEVER && static_cast<int>(CompareOp::LessEqual) == VK_COMPARE_OP_LESS_OR_EQUAL &&
              static_cast<int>(CompareOp::GreaterEqual) == VK_COMPARE_OP_GREATER_OR_EQUAL && static_cast<int>(CompareOp::Always) == VK_COMPARE_OP_ALWAYS);

namespace {
std::optional<std::uint32_t> findFamily(const std::vector<VkQueueFamilyProperties>& families, VkQueueFlags want, VkQueueFlags avoid) {
    for (std::uint32_t i = 0; i < families.size(); ++i)
        if ((families[i].queueFlags & want) == want && !(families[i].queueFlags & avoid) && families[i].queueCount > 0)
            return i;
    return std::nullopt;
}

// Pipeline cache blobs carry a header naming the adapter and a checksum, so a cache from another
// GPU, driver or a damaged file is ignored instead of reaching the driver.
struct CacheHeader {
    char magic[4] = {'H', 'N', 'Y', 'C'};
    std::uint32_t version = 1;
    std::uint32_t vendor = 0, device = 0, driver = 0;
    std::uint8_t uuid[VK_UUID_SIZE]{};
    std::uint64_t size = 0;
    std::uint64_t hash = 0;
};

std::uint64_t fnv1a(std::span<const std::byte> data) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::byte b : data) {
        h ^= static_cast<std::uint8_t>(b);
        h *= 1099511628211ull;
    }
    return h;
}

CacheHeader headerFor(const VkPhysicalDeviceProperties& p) {
    CacheHeader h;
    h.vendor = p.vendorID;
    h.device = p.deviceID;
    h.driver = p.driverVersion;
    std::memcpy(h.uuid, p.pipelineCacheUUID, VK_UUID_SIZE);
    return h;
}

std::span<const std::byte> acceptedCache(const std::vector<std::byte>& blob, const VkPhysicalDeviceProperties& p) {
    if (blob.size() < sizeof(CacheHeader))
        return {};
    CacheHeader h;
    std::memcpy(&h, blob.data(), sizeof h);
    CacheHeader want = headerFor(p);
    if (std::memcmp(h.magic, want.magic, 4) != 0 || h.version != want.version || h.vendor != want.vendor || h.device != want.device ||
        h.driver != want.driver || std::memcmp(h.uuid, want.uuid, VK_UUID_SIZE) != 0 || h.size != blob.size() - sizeof h)
        return {};
    std::span<const std::byte> data(blob.data() + sizeof h, h.size);
    return fnv1a(data) == h.hash ? data : std::span<const std::byte>{};
}
}

Result<std::unique_ptr<Device>> makeDevice(Instance::Impl& inst, const Adapter& chosen, const DeviceOptions& options) {
    auto& vki = inst.vki;
    VkPhysicalDevice pd = inst.physical[chosen.index];
    auto impl = std::make_unique<Device::Impl>();
    auto& d = *impl;
    d.instance = &inst;
    d.adapter = chosen;
    d.physical = pd;
    d.timing = options.timing || options.stageTiming;
    d.stageTiming = options.stageTiming;

    auto missing = lacking(vki, pd, options.needs);
    if (auto* error = std::get_if<Error>(&missing))
        return *error;
    if (const auto& names = std::get<std::vector<std::string>>(missing); !names.empty()) {
        std::string all;
        for (auto& name : names)
            all += (all.empty() ? "" : ", ") + name;
        return Error{ErrorCode::GpuFeature, "gpu.device", chosen.name + " has no " + all};
    }
    d.needs = options.needs;

    VkPhysicalDeviceDescriptorIndexingProperties indexing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &indexing};
    vki.vkGetPhysicalDeviceProperties2(pd, &props);
    d.limits = props.properties.limits;

    std::uint32_t count = 0;
    vki.vkGetPhysicalDeviceQueueFamilyProperties(pd, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vki.vkGetPhysicalDeviceQueueFamilyProperties(pd, &count, families.data());
    std::uint32_t graphics = *findFamily(families, VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT, 0);
    std::optional<std::uint32_t> compute, transfer;
    if (chosen.dedicatedCompute)
        compute = findFamily(families, VK_QUEUE_COMPUTE_BIT, VK_QUEUE_GRAPHICS_BIT);
    if (chosen.dedicatedTransfer)
        transfer = findFamily(families, VK_QUEUE_TRANSFER_BIT, VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT);

    float priority = 1.0f;
    std::vector<VkDeviceQueueCreateInfo> queueInfos;
    for (auto family : {std::optional<std::uint32_t>(graphics), compute, transfer}) {
        if (!family)
            continue;
        VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        q.queueFamilyIndex = *family;
        q.queueCount = 1;
        q.pQueuePriorities = &priority;
        queueInfos.push_back(q);
        d.families.push_back(*family);
    }

    VkPhysicalDeviceVulkan13Features have13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features have12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &have13};
    VkPhysicalDeviceVulkan11Features have11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &have12};
    VkPhysicalDeviceFeatures2 have{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &have11};
    vki.vkGetPhysicalDeviceFeatures2(pd, &have);

    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    v13.dynamicRendering = VK_TRUE;
    v13.synchronization2 = VK_TRUE;
    // Required by Vulkan 1.3; Slang lowers `discard` to demote-to-helper-invocation.
    v13.shaderDemoteToHelperInvocation = VK_TRUE;
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &v13};
    v12.timelineSemaphore = VK_TRUE;
    v12.bufferDeviceAddress = VK_TRUE;
    v12.descriptorIndexing = VK_TRUE;
    v12.runtimeDescriptorArray = VK_TRUE;
    v12.descriptorBindingPartiallyBound = VK_TRUE;
    v12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    v12.descriptorBindingStorageBufferUpdateAfterBind = VK_TRUE;
    v12.descriptorBindingStorageImageUpdateAfterBind = have12.descriptorBindingStorageImageUpdateAfterBind;
    v12.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
    v12.shaderSampledImageArrayNonUniformIndexing = have12.shaderSampledImageArrayNonUniformIndexing;
    v12.shaderStorageBufferArrayNonUniformIndexing = have12.shaderStorageBufferArrayNonUniformIndexing;
    v12.shaderStorageImageArrayNonUniformIndexing = have12.shaderStorageImageArrayNonUniformIndexing;
    v12.drawIndirectCount = have12.drawIndirectCount;
    VkPhysicalDeviceVulkan11Features v11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &v12};
    v11.shaderDrawParameters = have11.shaderDrawParameters;  // SV_VertexID and SV_InstanceID in Slang
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v11};
    features.features.samplerAnisotropy = have.features.samplerAnisotropy;
    features.features.textureCompressionBC = have.features.textureCompressionBC;
    features.features.largePoints = have.features.largePoints;
    features.features.wideLines = have.features.wideLines;
    features.features.alphaToOne = have.features.alphaToOne;
    features.features.independentBlend = d.independentBlend = have.features.independentBlend;
    features.features.multiDrawIndirect = have.features.multiDrawIndirect;
    features.features.shaderStorageImageWriteWithoutFormat = have.features.shaderStorageImageWriteWithoutFormat;
    features.features.shaderStorageImageReadWithoutFormat = have.features.shaderStorageImageReadWithoutFormat;
    FeatureChain wanted(options.needs, &features);
    for (const auto& feature : options.needs.features)
        wanted.at(feature) = VK_TRUE;
    d.multiDrawIndirect = have.features.multiDrawIndirect;
    d.alphaToOne = have.features.alphaToOne;
    d.storageImageUpdateAfterBind = have12.descriptorBindingStorageImageUpdateAfterBind == VK_TRUE;
    d.maxAnisotropy = have.features.samplerAnisotropy ? d.limits.maxSamplerAnisotropy : 1.0f;

    vki.vkEnumerateDeviceExtensionProperties(pd, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    vki.vkEnumerateDeviceExtensionProperties(pd, nullptr, &count, available.data());
    std::vector<const char*> extensions;
    if (inst.presentation)
        extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    bool budget = hasExtension(available, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (budget)
        extensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    for (const auto& name : options.needs.extensions)
        if (std::ranges::none_of(extensions, [&](const char* other) { return name == other; }))
            extensions.push_back(name.c_str());

    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &features};
    info.queueCreateInfoCount = static_cast<std::uint32_t>(queueInfos.size());
    info.pQueueCreateInfos = queueInfos.data();
    info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    if (VkResult r = vki.vkCreateDevice(pd, &info, nullptr, &d.device); r != VK_SUCCESS)
        return vkError("gpu.device", "vkCreateDevice (" + chosen.name + ")", r);
    volkLoadDeviceTable(&d.vk, d.device);
    auto& vk = d.vk;

    auto setupQueue = [&](std::size_t slot, std::uint32_t family) -> std::optional<Error> {
        auto& q = d.queues[slot];
        q.family = family;
        q.graphics = families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT;
        q.timestampBits = families[family].timestampValidBits;
        vk.vkGetDeviceQueue(d.device, family, 0, &q.queue);
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
        if (VkResult r = vk.vkCreateSemaphore(d.device, &sem, nullptr, &q.timeline); r != VK_SUCCESS)
            return vkError("gpu.device", "vkCreateSemaphore (timeline)", r);
        return std::nullopt;
    };
    if (auto e = setupQueue(0, graphics))
        return *e;
    if (compute) {
        if (auto e = setupQueue(1, *compute))
            return *e;
        d.slotOf[static_cast<int>(Queue::Compute)] = 1;
    }
    if (transfer) {
        if (auto e = setupQueue(2, *transfer))
            return *e;
        d.slotOf[static_cast<int>(Queue::Transfer)] = 2;
    }

    VmaVulkanFunctions functions{};
    functions.vkGetInstanceProcAddr = inst.gipa;
    functions.vkGetDeviceProcAddr = vki.vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo allocator{};
    allocator.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT | (budget ? VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT : 0);
    allocator.vulkanApiVersion = VK_API_VERSION_1_3;
    allocator.physicalDevice = pd;
    allocator.device = d.device;
    allocator.instance = inst.instance;
    allocator.pVulkanFunctions = &functions;
    if (VkResult r = vmaCreateAllocator(&allocator, &d.allocator); r != VK_SUCCESS)
        return vkError("gpu.device", "vmaCreateAllocator", r);

    // Bindless table: one update-after-bind set shared by every pipeline. The table is allocated
    // up front (32 bytes per texture on current drivers), so it asks for 256K entries rather than
    // everything the device could address.
    constexpr std::uint32_t tableSize = 1u << 18;
    auto cap = [](std::uint32_t want, std::uint32_t a, std::uint32_t b) { return std::min({want, a, b}); };
    d.bindlessLimits.textures = cap(tableSize, indexing.maxDescriptorSetUpdateAfterBindSampledImages, indexing.maxPerStageDescriptorUpdateAfterBindSampledImages);
    d.bindlessLimits.samplers = std::min(cap(2048, indexing.maxDescriptorSetUpdateAfterBindSamplers, indexing.maxPerStageDescriptorUpdateAfterBindSamplers),
                                         d.limits.maxSamplerAllocationCount / 2);
    d.bindlessLimits.buffers = cap(tableSize, indexing.maxDescriptorSetUpdateAfterBindStorageBuffers, indexing.maxPerStageDescriptorUpdateAfterBindStorageBuffers);
    d.bindlessLimits.storageImages = d.storageImageUpdateAfterBind
        ? cap(16384, indexing.maxDescriptorSetUpdateAfterBindStorageImages, indexing.maxPerStageDescriptorUpdateAfterBindStorageImages)
        : cap(16384, d.limits.maxDescriptorSetStorageImages, d.limits.maxPerStageDescriptorStorageImages);
    std::uint64_t total = std::uint64_t{d.bindlessLimits.textures} + d.bindlessLimits.samplers +
                          d.bindlessLimits.buffers + d.bindlessLimits.storageImages;
    const std::uint64_t dynamicSum = std::uint64_t{d.bindlessLimits.textures} + d.bindlessLimits.buffers + d.bindlessLimits.storageImages;
    if (total > indexing.maxPerStageUpdateAfterBindResources && indexing.maxPerStageUpdateAfterBindResources > d.bindlessLimits.samplers && dynamicSum > 0) {
        double scale = static_cast<double>(indexing.maxPerStageUpdateAfterBindResources - d.bindlessLimits.samplers) /
                       static_cast<double>(dynamicSum);
        d.bindlessLimits.textures = static_cast<std::uint32_t>(d.bindlessLimits.textures * scale);
        d.bindlessLimits.buffers = static_cast<std::uint32_t>(d.bindlessLimits.buffers * scale);
        d.bindlessLimits.storageImages = static_cast<std::uint32_t>(d.bindlessLimits.storageImages * scale);
    }
    VkDescriptorSetLayoutBinding bindings[4]{};
    VkDescriptorType types[4] = {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER,
                                 VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    std::uint32_t counts[4] = {d.bindlessLimits.textures, d.bindlessLimits.samplers,
                               d.bindlessLimits.buffers, d.bindlessLimits.storageImages};
    VkDescriptorBindingFlags flags[4];
    VkDescriptorPoolSize sizes[4];
    for (int i = 0; i < 4; ++i) {
        bindings[i] = {static_cast<std::uint32_t>(i), types[i], counts[i], VK_SHADER_STAGE_ALL, nullptr};
        flags[i] = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
        if (i != StorageImageBinding || d.storageImageUpdateAfterBind)
            flags[i] |= VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
        sizes[i] = {types[i], counts[i]};
    }
    VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlags{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
    bindingFlags.bindingCount = 4;
    bindingFlags.pBindingFlags = flags;
    VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, &bindingFlags};
    setInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    setInfo.bindingCount = 4;
    setInfo.pBindings = bindings;
    if (VkResult r = vk.vkCreateDescriptorSetLayout(d.device, &setInfo, nullptr, &d.setLayout); r != VK_SUCCESS)
        return vkError("gpu.bindless", "vkCreateDescriptorSetLayout", r);
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 4;
    poolInfo.pPoolSizes = sizes;
    if (VkResult r = vk.vkCreateDescriptorPool(d.device, &poolInfo, nullptr, &d.descriptorPool); r != VK_SUCCESS)
        return vkError("gpu.bindless", "vkCreateDescriptorPool", r);
    VkDescriptorSetAllocateInfo setAlloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    setAlloc.descriptorPool = d.descriptorPool;
    setAlloc.descriptorSetCount = 1;
    setAlloc.pSetLayouts = &d.setLayout;
    if (VkResult r = vk.vkAllocateDescriptorSets(d.device, &setAlloc, &d.set); r != VK_SUCCESS)
        return vkError("gpu.bindless", "vkAllocateDescriptorSets", r);
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, 128};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &d.setLayout;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    if (VkResult r = vk.vkCreatePipelineLayout(d.device, &layoutInfo, nullptr, &d.layout); r != VK_SUCCESS)
        return vkError("gpu.bindless", "vkCreatePipelineLayout", r);

    auto initial = acceptedCache(options.pipelineCache, props.properties);
    d.cacheLoaded = !initial.empty();
    VkPipelineCacheCreateInfo cacheInfo{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    cacheInfo.initialDataSize = initial.size();
    cacheInfo.pInitialData = initial.data();
    if (VkResult r = vk.vkCreatePipelineCache(d.device, &cacheInfo, nullptr, &d.cache); r != VK_SUCCESS) {
        // A driver may still reject data that passed the header check; start empty instead.
        cacheInfo.initialDataSize = 0;
        cacheInfo.pInitialData = nullptr;
        d.cacheLoaded = false;
        if (VkResult again = vk.vkCreatePipelineCache(d.device, &cacheInfo, nullptr, &d.cache); again != VK_SUCCESS)
            return vkError("gpu.device", "vkCreatePipelineCache", again);
    }

    if (d.timing) {
        VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        q.queryType = VK_QUERY_TYPE_TIMESTAMP;
        q.queryCount = Device::Impl::timedSubmissions * 2;
        if (VkResult r = vk.vkCreateQueryPool(d.device, &q, nullptr, &d.queries); r != VK_SUCCESS)
            return vkError("gpu.device", "vkCreateQueryPool", r);
    }

    VkBufferCreateInfo ringInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ringInfo.size = options.uploadRing;
    ringInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo ringAlloc{};
    ringAlloc.usage = VMA_MEMORY_USAGE_AUTO;
    ringAlloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{};
    if (VkResult r = vmaCreateBuffer(d.allocator, &ringInfo, &ringAlloc, &d.ring.buffer, &d.ring.allocation, &mapped); r != VK_SUCCESS)
        return vkError("gpu.uploadRing", "vmaCreateBuffer", r);
    d.ring.mapped = static_cast<std::byte*>(mapped.pMappedData);
    d.ring.size = options.uploadRing;
    return Device::Impl::wrap(std::move(impl));
}
}

using namespace detail;

// ---------------------------------------------------------------------------------------------
Device::Impl::~Impl() {
    if (!device)
        return;
    vk.vkDeviceWaitIdle(device);
    for (auto& g : garbage)
        g.release();
    garbage.clear();
    for (auto& s : buffers.slots) if (s.live) vmaDestroyBuffer(allocator, s.value.buffer, s.value.allocation);
    for (auto& s : textures.slots)
        if (s.live)
            destroyTexture(s.value);
    for (auto& s : pipelines.slots) if (s.live) vk.vkDestroyPipeline(device, s.value.pipeline, nullptr);
    for (auto& s : samplers.slots) if (s.live) vk.vkDestroySampler(device, s.value.sampler, nullptr);
    auto destroyPool = [&](CommandPool& pool) {
        for (const auto queries : pool.markers) vk.vkDestroyQueryPool(device, queries, nullptr);
        if (pool.pool) vk.vkDestroyCommandPool(device, pool.pool, nullptr);
    };
    destroyPool(batch.pool);
    for (auto& r : retired)
        destroyPool(r.pool);
    for (auto& [family, pools] : idle)
        for (auto& p : pools)
            destroyPool(p);
    if (ring.buffer)
        vmaDestroyBuffer(allocator, ring.buffer, ring.allocation);
    if (queries) vk.vkDestroyQueryPool(device, queries, nullptr);
    if (cache) vk.vkDestroyPipelineCache(device, cache, nullptr);
    if (layout) vk.vkDestroyPipelineLayout(device, layout, nullptr);
    if (descriptorPool) vk.vkDestroyDescriptorPool(device, descriptorPool, nullptr);
    if (setLayout) vk.vkDestroyDescriptorSetLayout(device, setLayout, nullptr);
    for (auto& q : queues)
        if (q.timeline)
            vk.vkDestroySemaphore(device, q.timeline, nullptr);
    if (allocator)
        vmaDestroyAllocator(allocator);
    vk.vkDestroyDevice(device, nullptr);
}

Timeline Device::Impl::completed() const {
    Timeline done{};
    for (std::size_t i = 0; i < QueueSlots; ++i)
        if (queues[i].timeline)
            vk.vkGetSemaphoreCounterValue(device, queues[i].timeline, &done[i]);
    return done;
}

bool Device::Impl::reached(QueueValue v) const {
    if (v.value == 0)
        return true;
    std::uint64_t done = 0;
    vk.vkGetSemaphoreCounterValue(device, queues[v.slot].timeline, &done);
    return done >= v.value;
}

std::optional<Error> Device::Impl::waitFor(const Timeline& values, std::uint64_t timeout) const {
    VkSemaphore semaphores[QueueSlots];
    std::uint64_t targets[QueueSlots];
    std::uint32_t n = 0;
    for (std::size_t i = 0; i < QueueSlots; ++i)
        if (values[i] && queues[i].timeline) {
            semaphores[n] = queues[i].timeline;
            targets[n++] = values[i];
        }
    if (n == 0)
        return std::nullopt;
    VkSemaphoreWaitInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
    info.semaphoreCount = n;
    info.pSemaphores = semaphores;
    info.pValues = targets;
    VkResult r = vk.vkWaitSemaphores(device, &info, timeout);
    if (r == VK_TIMEOUT)
        return Error{ErrorCode::GpuFailure, "gpu.wait", "timed out waiting for the GPU"};
    if (r != VK_SUCCESS)
        return vkError("gpu.wait", "vkWaitSemaphores", r);
    return std::nullopt;
}

void Device::Impl::collect(bool all) {
    Timeline done = completed();
    for (std::size_t i = 0; i < retired.size();) {
        if (done[retired[i].when.slot] >= retired[i].when.value) {
            // The timeline has completed. Read before handing this pool to another recorder.
            auto& pool = retired[i].pool;
            if (pool.names.size() > 1) {
                const auto at = retired[i].when;
                const auto key = std::uint64_t{at.slot} << 56 | at.value;
                if (timed.contains(key)) {
                    auto& result = stages.try_emplace(key, std::vector<StageTime>{}).first->second;
                    std::vector<std::uint64_t> ticks(pool.names.size());
                    auto status = VK_SUCCESS;
                    for (std::size_t from = 0; from < ticks.size() && status == VK_SUCCESS; from += CommandPool::markerBlock) {
                        const auto count = std::min<std::size_t>(CommandPool::markerBlock, ticks.size() - from);
                        status = vk.vkGetQueryPoolResults(device, pool.markers[from / CommandPool::markerBlock], 0, std::uint32_t(count),
                                                          count * sizeof(ticks[0]), ticks.data() + from, sizeof(ticks[0]), VK_QUERY_RESULT_64_BIT);
                    }
                    if (status != VK_SUCCESS) {
                        result = vkError("gpu.stages", "vkGetQueryPoolResults", status);
                    } else if (auto* out = std::get_if<std::vector<StageTime>>(&result)) {
                        const auto bits = queues[at.slot].timestampBits;
                        const auto mask = bits >= 64 ? ~0ull : (1ull << bits) - 1;
                        for (std::size_t k = 1; k < pool.names.size(); ++k) {
                            auto delta = (ticks[k] - ticks[k-1]) & mask;
                            out->push_back({pool.listIndex, std::move(pool.names[k]), double(delta) * limits.timestampPeriod / 1e6});
                        }
                    }
                }
            }
            giveBack(std::move(retired[i].pool));
            retired[i] = std::move(retired.back());
            retired.pop_back();
        } else {
            ++i;
        }
    }
    std::uint64_t oldestOpen;
    {
        std::scoped_lock guard(poolLock);
        oldestOpen = openLists.empty() ? UINT64_MAX : *openLists.begin();
    }
    const auto start = std::chrono::steady_clock::now();
    std::erase_if(garbage, [&](Garbage& g) {
        // Giving memory back takes drivers about a millisecond for 10 MiB, and frames have to go on.
        if (!all && std::chrono::steady_clock::now() - start > std::chrono::milliseconds(1)) return false;
        for (std::size_t q = 0; q < QueueSlots; ++q)
            if (g.after[q] > done[q])
                return false;
        if (g.listSerial > oldestOpen)
            return false;
        g.release();
        return true;
    });
}

void Device::Impl::defer(const Tracking& t, std::function<void()> release) {
    Garbage g;
    g.after = t.lastUse;
    if (t.ready.value)
        g.after[t.ready.slot] = std::max(g.after[t.ready.slot], t.ready.value);
    {
        std::scoped_lock guard(poolLock);
        g.listSerial = nextSerial;
    }
    g.release = std::move(release);
    garbage.push_back(std::move(g));
}

CommandPool Device::Impl::takePool(std::uint32_t family) {
    CommandPool pool;
    {
        std::scoped_lock guard(poolLock);
        auto& list = idle[family];
        if (!list.empty()) {
            pool = std::move(list.back());
            list.pop_back();
        }
    }
    if (pool.pool) {
        vk.vkResetCommandPool(device, pool.pool, 0);
        pool.used = 0;
        pool.names.clear();
        return pool;
    }
    VkCommandPoolCreateInfo info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    info.queueFamilyIndex = family;
    pool.family = family;
    if (vk.vkCreateCommandPool(device, &info, nullptr, &pool.pool) != VK_SUCCESS)
        pool.pool = VK_NULL_HANDLE;
    return pool;
}

void Device::Impl::giveBack(CommandPool pool) {
    if (!pool.pool)
        return;
    std::scoped_lock guard(poolLock);
    idle[pool.family].push_back(std::move(pool));
}

VkCommandBuffer Device::Impl::nextBuffer(CommandPool& pool) {
    if (pool.used < pool.buffers.size())
        return pool.buffers[pool.used++];
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = pool.pool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vk.vkAllocateCommandBuffers(device, &alloc, &cmd) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    pool.buffers.push_back(cmd);
    ++pool.used;
    return cmd;
}

std::uint32_t Device::Impl::allocateSlot(int binding) {
    std::uint32_t capacity = binding == TextureBinding ? bindlessLimits.textures
                           : binding == SamplerBinding ? bindlessLimits.samplers
                           : binding == BufferBinding  ? bindlessLimits.buffers
                                                       : bindlessLimits.storageImages;
    auto& free = freeSlots[binding];
    if (free.empty() && nextSlot[binding] >= capacity) collect(true);
    if (!free.empty()) {
        std::uint32_t slot = free.back();
        free.pop_back();
        return slot;
    }
    if (nextSlot[binding] >= capacity)
        return NoSlot;
    return nextSlot[binding]++;
}

void Device::Impl::freeSlot(int binding, std::uint32_t slot) {
    if (slot != NoSlot)
        freeSlots[binding].push_back(slot);
}

void Device::Impl::writeTexture(std::uint32_t slot, VkImageView view) {
    VkDescriptorImageInfo image{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.dstBinding = TextureBinding;
    w.dstArrayElement = slot;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    w.pImageInfo = &image;
    vk.vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
}

void Device::Impl::writeSampler(std::uint32_t slot, VkSampler sampler) {
    VkDescriptorImageInfo image{sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.dstBinding = SamplerBinding;
    w.dstArrayElement = slot;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    w.pImageInfo = &image;
    vk.vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
}

void Device::Impl::writeBuffer(std::uint32_t slot, VkBuffer buffer, std::uint64_t size) {
    VkDescriptorBufferInfo info{buffer, 0, size};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.dstBinding = BufferBinding;
    w.dstArrayElement = slot;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.pBufferInfo = &info;
    vk.vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
}

VkImageView Device::Impl::createView(VkImage image, Format format, std::uint32_t mips, TextureDimension dimension,
                                     std::uint32_t layers, std::uint32_t usage) {
    VkImageViewUsageCreateInfo viewUsage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
    const bool stripStorage = (usage & StorageImage) && (usage & (Sampled | RenderTarget | DepthTarget));
    if (stripStorage) {
        if (usage & RenderTarget) viewUsage.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (usage & DepthTarget) viewUsage.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        if (usage & Sampled) viewUsage.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, stripStorage ? &viewUsage : nullptr};
    info.image = image;
    info.viewType = dimension == TextureDimension::Cube ? VK_IMAGE_VIEW_TYPE_CUBE
                  : dimension == TextureDimension::Tex2DArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
                  : dimension == TextureDimension::Tex3D ? VK_IMAGE_VIEW_TYPE_3D
                                                              : VK_IMAGE_VIEW_TYPE_2D;
    info.format = toVk(format);
    info.subresourceRange = {static_cast<VkImageAspectFlags>(isDepth(format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, mips, 0,
                             dimension == TextureDimension::Cube ? 6u : dimension == TextureDimension::Tex3D ? 1u : layers};
    VkImageView view = VK_NULL_HANDLE;
    vk.vkCreateImageView(device, &info, nullptr, &view);
    return view;
}

VkSharingMode Device::Impl::sharing(bool shared, std::uint32_t& count, const std::uint32_t*& list) const {
    if (!shared || families.size() < 2) {
        count = 0;
        list = nullptr;
        return VK_SHARING_MODE_EXCLUSIVE;
    }
    count = static_cast<std::uint32_t>(families.size());
    list = families.data();
    return VK_SHARING_MODE_CONCURRENT;
}

Ticket Device::Impl::ticket(QueueValue v) const {
    Queue q = v.slot == 1 ? Queue::Compute : v.slot == 2 ? Queue::Transfer : Queue::Graphics;
    return Ticket{q, v.value};
}

QueueValue Device::Impl::resolve(Ticket t) const {
    return QueueValue{slotOf[static_cast<int>(t.queue)], t.value};
}

// ---------------------------------------------------------------------------------------------
Device::Device(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Device::~Device() = default;
const Adapter& Device::adapter() const noexcept { return impl_->adapter; }
BindlessLimits Device::bindlessLimits() const noexcept { return impl_->bindlessLimits; }

Result<std::vector<std::byte>> Device::pipelineCache() const {
    auto& d = *impl_;
    std::size_t size = 0;
    if (VkResult r = d.vk.vkGetPipelineCacheData(d.device, d.cache, &size, nullptr); r != VK_SUCCESS)
        return vkError("gpu.pipelineCache", "vkGetPipelineCacheData", r);
    std::vector<std::byte> data(size);
    if (VkResult r = d.vk.vkGetPipelineCacheData(d.device, d.cache, &size, data.data()); r != VK_SUCCESS && r != VK_INCOMPLETE)
        return vkError("gpu.pipelineCache", "vkGetPipelineCacheData", r);
    data.resize(size);
    VkPhysicalDeviceProperties props;
    d.instance->vki.vkGetPhysicalDeviceProperties(d.physical, &props);
    CacheHeader h = headerFor(props);
    h.size = data.size();
    h.hash = fnv1a(data);
    std::vector<std::byte> blob(sizeof h + data.size());
    std::memcpy(blob.data(), &h, sizeof h);
    if (!data.empty())
        std::memcpy(blob.data() + sizeof h, data.data(), data.size());
    return blob;
}
}
