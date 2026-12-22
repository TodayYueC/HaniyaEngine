// Device creation, resources, the bindless table, pipelines, the pipeline cache, deferred release
// and memory budgets of haniya_gpu's Vulkan back end.
#include "Internal.hpp"

#include <algorithm>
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
        return {VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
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

void imageBarrier(const VolkDeviceTable& vk, VkCommandBuffer cmd, VkImage image, bool depth, VkImageLayout from, VkImageLayout to,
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
    b.subresourceRange = {static_cast<VkImageAspectFlags>(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0,
                          VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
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
constexpr int TextureBinding = 0, SamplerBinding = 1, BufferBinding = 2, StorageImageBinding = 3;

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
    features.features.largePoints = have.features.largePoints;
    features.features.multiDrawIndirect = have.features.multiDrawIndirect;
    features.features.shaderStorageImageWriteWithoutFormat = have.features.shaderStorageImageWriteWithoutFormat;
    features.features.shaderStorageImageReadWithoutFormat = have.features.shaderStorageImageReadWithoutFormat;
    d.multiDrawIndirect = have.features.multiDrawIndirect;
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
        if (pool.markers) vk.vkDestroyQueryPool(device, pool.markers, nullptr);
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

void Device::Impl::collect() {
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
                    std::uint64_t ticks[CommandPool::maxMarkers]{};
                    auto status = vk.vkGetQueryPoolResults(device, pool.markers, 0, std::uint32_t(pool.names.size()),
                                                           sizeof ticks, ticks, sizeof(ticks[0]), VK_QUERY_RESULT_64_BIT);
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
    std::vector<std::function<void()>> releases;
    std::erase_if(garbage, [&](Garbage& g) {
        for (std::size_t q = 0; q < QueueSlots; ++q)
            if (g.after[q] > done[q])
                return false;
        if (g.listSerial > oldestOpen)
            return false;
        releases.push_back(std::move(g.release));
        return true;
    });
    for (auto& r : releases)
        r();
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
                                                              : VK_IMAGE_VIEW_TYPE_2D;
    info.format = toVk(format);
    info.subresourceRange = {static_cast<VkImageAspectFlags>(isDepth(format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, mips, 0,
                             dimension == TextureDimension::Cube ? 6u : layers};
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

Result<BufferHandle> Device::createBuffer(const BufferDesc& desc, std::span<const std::byte> initial) {
    auto& d = *impl_;
    if (desc.size == 0)
        return Error{ErrorCode::OutOfRange, "buffer.size", "buffer '" + desc.label + "' has size 0"};
    // Storage descriptors expose the complete allocation to shader length queries.
    if ((desc.usage & Storage) && desc.size > d.limits.maxStorageBufferRange)
        return Error{ErrorCode::OutOfRange, "buffer.size", "storage buffer '" + desc.label +
                     "' exceeds maxStorageBufferRange (" + std::to_string(d.limits.maxStorageBufferRange) + " bytes)"};
    if (initial.size() > desc.size)
        return Error{ErrorCode::OutOfRange, "buffer.initial",
                     "initial data (" + std::to_string(initial.size()) + " bytes) exceeds buffer '" + desc.label + "' (" + std::to_string(desc.size) + ")"};
    if (desc.usage == 0)
        return Error{ErrorCode::InvalidValue, "buffer.usage", "buffer '" + desc.label + "' has no usage"};
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = desc.size;
    if (desc.usage & Vertex) info.usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (desc.usage & Index) info.usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (desc.usage & Uniform) info.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (desc.usage & Storage) info.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if (desc.usage & TransferSource) info.usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (desc.usage & TransferDestination) info.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (desc.usage & Indirect) info.usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    if (desc.memory == Memory::Device)
        info.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;  // the upload ring writes device buffers
    info.sharingMode = d.sharing(true, info.queueFamilyIndexCount, info.pQueueFamilyIndices);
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
    object.label = desc.label;
    VmaAllocationInfo allocated{};
    if (VkResult r = vmaCreateBuffer(d.allocator, &info, &alloc, &object.buffer, &object.allocation, &allocated); r != VK_SUCCESS)
        return vkError("buffer." + desc.label, "vmaCreateBuffer", r);
    object.mapped = allocated.pMappedData;
    if (object.mapped && !initial.empty()) {
        std::memcpy(object.mapped, initial.data(), initial.size());
        vmaFlushAllocation(d.allocator, object.allocation, 0, VK_WHOLE_SIZE);
    }
    std::unique_lock guard(d.lock);
    if (desc.usage & Storage) {
        object.slot = d.allocateSlot(BufferBinding);
        if (object.slot == NoSlot) {
            vmaDestroyBuffer(d.allocator, object.buffer, object.allocation);
            return Error{ErrorCode::OutOfRange, "buffer." + desc.label,
                         "the bindless table is full (" + std::to_string(d.bindlessLimits.buffers) + " storage buffers)"};
        }
        d.writeBuffer(object.slot, object.buffer, object.size);
    }
    auto handle = d.buffers.add<BufferHandle>(std::move(object));
    if (!initial.empty() && desc.memory == Memory::Device) {
        auto landed = d.uploadBuffer(*d.buffers.get(handle), initial, 0);
        if (auto* error = std::get_if<Error>(&landed)) {
            Error e = *error;
            auto taken = d.buffers.take(handle);
            d.defer(*taken, [&d, b = *taken] {
                vmaDestroyBuffer(d.allocator, b.buffer, b.allocation);
                d.freeSlot(BufferBinding, b.slot);
            });
            return e;
        }
    }
    return handle;
}

Result<TextureHandle> Device::createTexture(const TextureDesc& desc) {
    auto& d = *impl_;
    auto where = "texture." + desc.label;
    const auto side = desc.dimension == TextureDimension::Cube ? d.limits.maxImageDimensionCube : d.limits.maxImageDimension2D;
    if (desc.width == 0 || desc.height == 0 || desc.width > side || desc.height > side)
        return Error{ErrorCode::OutOfRange, "texture.size", "texture '" + desc.label + "' must be 1.." + std::to_string(side) +
                                                                " pixels on each side on " + d.adapter.name};
    std::uint32_t maxMips = std::bit_width(std::max(desc.width, desc.height));
    if (desc.mips == 0 || desc.mips > maxMips)
        return Error{ErrorCode::OutOfRange, where, "texture '" + desc.label + "' needs 1.." + std::to_string(maxMips) + " mip levels"};
    bool depth = isDepth(desc.format);
    if (depth && (desc.usage & RenderTarget))
        return Error{ErrorCode::InvalidValue, "texture.usage", "depth texture '" + desc.label + "' cannot be a colour render target"};
    if (!depth && (desc.usage & DepthTarget))
        return Error{ErrorCode::InvalidValue, "texture.usage", "colour texture '" + desc.label + "' cannot be a depth target"};
    if (desc.dimension == TextureDimension::Tex2D && desc.layers != 1)
        return Error{ErrorCode::InvalidValue, where, "2D texture '" + desc.label + "' must have layers = 1"};
    if (desc.dimension == TextureDimension::Cube && (desc.layers != 6 || desc.width != desc.height))
        return Error{ErrorCode::InvalidValue, where, "cube texture '" + desc.label + "' must be square with 6 layers"};
    if (desc.dimension == TextureDimension::Tex2DArray && (desc.layers == 0 || desc.layers > d.limits.maxImageArrayLayers))
        return Error{ErrorCode::OutOfRange, where, "texture array '" + desc.label + "' layers out of range"};
    if ((desc.usage & (RenderTarget | DepthTarget)) && desc.layers != 1)
        return Error{ErrorCode::InvalidValue, "texture.usage", "render target '" + desc.label + "' must have one layer"};
    if ((desc.usage & (RenderTarget | DepthTarget)) && desc.mips != 1)
        return Error{ErrorCode::InvalidValue, "texture.usage", "render target '" + desc.label + "' must have one mip level"};
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    if (desc.dimension == TextureDimension::Cube)
        info.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = toVk(desc.format);
    info.extent = {desc.width, desc.height, 1};
    info.mipLevels = desc.mips;
    info.arrayLayers = desc.layers;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    VkFormatFeatureFlags need = 0;
    if (desc.usage & RenderTarget) { info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT; need |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT; }
    if (desc.usage & DepthTarget) { info.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT; need |= VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT; }
    if (desc.usage & Sampled) { info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT; need |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT; }
    if (desc.usage & CopySource) { info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT; need |= VK_FORMAT_FEATURE_TRANSFER_SRC_BIT; }
    if (desc.usage & CopyDestination) { info.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT; need |= VK_FORMAT_FEATURE_TRANSFER_DST_BIT; }
    if (desc.usage & StorageImage) { info.usage |= VK_IMAGE_USAGE_STORAGE_BIT; need |= VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT; }
    if (info.usage == 0)
        return Error{ErrorCode::InvalidValue, "texture.usage", "texture '" + desc.label + "' has no usage"};
    VkFormatProperties formatProps;
    d.instance->vki.vkGetPhysicalDeviceFormatProperties(d.physical, info.format, &formatProps);
    if ((formatProps.optimalTilingFeatures & need) != need)
        return Error{ErrorCode::GpuFeature, where, std::string(formatName(desc.format)) + " does not support the requested usage on " + d.adapter.name};
    info.sharingMode = d.sharing((desc.usage & CopyDestination) != 0, info.queueFamilyIndexCount, info.pQueueFamilyIndices);
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    TextureObject object;
    object.format = desc.format;
    object.dimension = desc.dimension;
    object.width = desc.width;
    object.height = desc.height;
    object.mips = desc.mips;
    object.layers = desc.layers;
    object.usage = desc.usage;
    object.label = desc.label;
    if (VkResult r = vmaCreateImage(d.allocator, &info, &alloc, &object.image, &object.allocation, nullptr); r != VK_SUCCESS)
        return vkError(where, "vmaCreateImage", r);
    // Transfer-only images are valid copy sources but cannot have a Vulkan image view.
    if (desc.usage & (Sampled | RenderTarget | DepthTarget | StorageImage))
        object.view = d.createView(object.image, desc.format, desc.mips, desc.dimension, desc.layers, desc.usage);
    std::unique_lock guard(d.lock);
    if (desc.usage & Sampled) {
        object.slot = d.allocateSlot(TextureBinding);
        if (object.slot == NoSlot) {
            d.vk.vkDestroyImageView(d.device, object.view, nullptr);
            vmaDestroyImage(d.allocator, object.image, object.allocation);
            return Error{ErrorCode::OutOfRange, where, "the bindless table is full (" + std::to_string(d.bindlessLimits.textures) + " textures)"};
        }
        d.writeTexture(object.slot, object.view);
    }
    return d.textures.add<TextureHandle>(std::move(object));
}

Result<SamplerHandle> Device::createSampler(const SamplerDesc& desc) {
    auto& d = *impl_;
    auto where = "sampler." + desc.label;
    if (!(desc.anisotropy >= 1.0f) || !std::isfinite(desc.anisotropy))
        return Error{ErrorCode::OutOfRange, where, "anisotropy must be a finite value of at least 1"};
    VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.magFilter = info.minFilter = desc.filter == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    info.mipmapMode = desc.mipFilter == Filter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    const auto mode = [](AddressMode a) {
        return a == AddressMode::Repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT
             : a == AddressMode::Mirror ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT
                                        : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    };
    info.addressModeU = info.addressModeW = mode(desc.address);
    info.addressModeV = mode(desc.addressV.value_or(desc.address));
    float anisotropy = std::min(desc.anisotropy, d.maxAnisotropy);
    info.anisotropyEnable = anisotropy > 1.0f;
    info.maxAnisotropy = anisotropy;
    info.maxLod = VK_LOD_CLAMP_NONE;
    SamplerObject object;
    if (VkResult r = d.vk.vkCreateSampler(d.device, &info, nullptr, &object.sampler); r != VK_SUCCESS)
        return vkError(where, "vkCreateSampler", r);
    std::unique_lock guard(d.lock);
    object.slot = d.allocateSlot(SamplerBinding);
    if (object.slot == NoSlot) {
        d.vk.vkDestroySampler(d.device, object.sampler, nullptr);
        return Error{ErrorCode::OutOfRange, where, "the bindless table is full (" + std::to_string(d.bindlessLimits.samplers) + " samplers)"};
    }
    d.writeSampler(object.slot, object.sampler);
    return d.samplers.add<SamplerHandle>(std::move(object));
}

namespace {
Result<VkShaderModule> shaderModule(Device::Impl& d, const ShaderStage& stage, const std::string& where) {
    if (stage.spirv.empty())
        return Error{ErrorCode::InvalidValue, where, "SPIR-V is required for every stage"};
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = stage.spirv.size_bytes();
    info.pCode = stage.spirv.data();
    VkShaderModule module = VK_NULL_HANDLE;
    if (VkResult r = d.vk.vkCreateShaderModule(d.device, &info, nullptr, &module); r != VK_SUCCESS)
        return vkError(where, "vkCreateShaderModule", r);
    return module;
}

std::optional<Error> checkConstants(std::uint32_t bytes, const std::string& where) {
    if (bytes > 128 || bytes % 4 != 0)
        return Error{ErrorCode::OutOfRange, where, "push constants must be a multiple of 4 and at most 128 bytes"};
    return std::nullopt;
}
}

Result<PipelineHandle> Device::createPipeline(const GraphicsPipelineDesc& desc) {
    auto& d = *impl_;
    auto where = "pipeline." + (desc.label.empty() ? std::string("unnamed") : desc.label);
    if (desc.vertex.spirv.empty() || desc.fragment.spirv.empty())
        return Error{ErrorCode::InvalidValue, where, "vertex and fragment SPIR-V are required"};
    if (auto e = checkConstants(desc.pushConstantBytes, where))
        return *e;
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

    auto& vk = d.vk;
    auto vertex = shaderModule(d, desc.vertex, where);
    if (auto* e = std::get_if<Error>(&vertex))
        return *e;
    auto fragment = shaderModule(d, desc.fragment, where);
    if (auto* e = std::get_if<Error>(&fragment)) {
        vk.vkDestroyShaderModule(d.device, std::get<VkShaderModule>(vertex), nullptr);
        return *e;
    }
    VkShaderModule modules[2] = {std::get<VkShaderModule>(vertex), std::get<VkShaderModule>(fragment)};
    const ShaderStage* stages[2] = {&desc.vertex, &desc.fragment};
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
                      : desc.topology == Topology::Points ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                                                          : VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = desc.cull == Cull::None ? VK_CULL_MODE_NONE : desc.cull == Cull::Back ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_FRONT_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;  // with the flipped viewport, matching the engine's y-up convention
    raster.lineWidth = 1.0f;
    raster.depthBiasEnable = desc.depthBias != 0 || desc.depthBiasSlope != 0;
    raster.depthBiasConstantFactor = desc.depthBias;
    raster.depthBiasSlopeFactor = desc.depthBiasSlope;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = desc.depth.has_value();
    depth.depthWriteEnable = desc.depth.has_value() && desc.depthWrite;
    depth.depthCompareOp = static_cast<VkCompareOp>(desc.depthCompare);  // CompareOp mirrors VkCompareOp
    std::vector<VkPipelineColorBlendAttachmentState> blends(desc.colors.size());
    for (auto& b : blends) {
        b.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        b.blendEnable = desc.blend != Blend::Opaque;
        b.colorBlendOp = VK_BLEND_OP_ADD;
        b.alphaBlendOp = VK_BLEND_OP_ADD;
        if (desc.blend == Blend::Multiply) {
            b.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
            b.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            b.srcAlphaBlendFactor = VK_BLEND_FACTOR_DST_ALPHA;
            b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        } else {
            b.srcColorBlendFactor = desc.blend == Blend::Premultiplied ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA;
            b.dstColorBlendFactor = desc.blend == Blend::Additive ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            b.dstAlphaBlendFactor = desc.blend == Blend::Additive ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        }
    }
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = static_cast<std::uint32_t>(blends.size());
    blend.pAttachments = blends.data();
    VkDynamicState dynamics[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_FRONT_FACE};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 3;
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
    info.layout = d.layout;
    VkResult r = vk.vkCreateGraphicsPipelines(d.device, d.cache, 1, &info, nullptr, &object.pipeline);
    vk.vkDestroyShaderModule(d.device, modules[0], nullptr);
    vk.vkDestroyShaderModule(d.device, modules[1], nullptr);
    if (r != VK_SUCCESS)
        return vkError(where, "vkCreateGraphicsPipelines", r);
    std::unique_lock guard(d.lock);
    return d.pipelines.add<PipelineHandle>(std::move(object));
}

Result<PipelineHandle> Device::createPipeline(const ComputePipelineDesc& desc) {
    auto& d = *impl_;
    auto where = "pipeline." + (desc.label.empty() ? std::string("unnamed") : desc.label);
    if (auto e = checkConstants(desc.pushConstantBytes, where))
        return *e;
    auto module = shaderModule(d, desc.compute, where);
    if (auto* e = std::get_if<Error>(&module))
        return *e;
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = std::get<VkShaderModule>(module);
    info.stage.pName = desc.compute.entry.c_str();
    info.layout = d.layout;
    PipelineObject object;
    object.compute = true;
    object.pushConstantBytes = desc.pushConstantBytes;
    VkResult r = d.vk.vkCreateComputePipelines(d.device, d.cache, 1, &info, nullptr, &object.pipeline);
    d.vk.vkDestroyShaderModule(d.device, info.stage.module, nullptr);
    if (r != VK_SUCCESS)
        return vkError(where, "vkCreateComputePipelines", r);
    std::unique_lock guard(d.lock);
    return d.pipelines.add<PipelineHandle>(std::move(object));
}

namespace {
Error stale(const char* what) {
    return Error{ErrorCode::StaleHandle, what, std::string(what) + " handle is stale, foreign or already destroyed"};
}
}

std::optional<Error> Device::destroy(BufferHandle h) {
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    if (!d.buffers.get(h))
        return stale("buffer");
    if (d.batch.open)
        if (auto flushed = d.flushBatch(); std::holds_alternative<Error>(flushed))
            return std::get<Error>(flushed);
    d.releaseBuffer(h);
    d.collect();
    return std::nullopt;
}

void Device::Impl::releaseBuffer(BufferHandle h) {
    auto b = *buffers.take(h);
    defer(b, [this, b] {
        vmaDestroyBuffer(allocator, b.buffer, b.allocation);
        freeSlot(BufferBinding, b.slot);
    });
}

std::optional<Error> Device::destroy(TextureHandle h) {
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    TextureObject* t = d.textures.get(h);
    if (!t)
        return stale("texture");
    if (!t->allocation)
        return Error{ErrorCode::InvalidValue, "texture", "swapchain images belong to their swapchain"};
    if (d.batch.open)
        if (auto flushed = d.flushBatch(); std::holds_alternative<Error>(flushed))
            return std::get<Error>(flushed);
    auto object = *d.textures.take(h);
    d.defer(object, [&d, object] { d.destroyTexture(object); });
    d.collect();
    return std::nullopt;
}

std::optional<Error> Device::destroy(SamplerHandle h) {
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    auto object = d.samplers.take(h);
    if (!object)
        return stale("sampler");
    d.defer(*object, [&d, s = *object] {
        d.vk.vkDestroySampler(d.device, s.sampler, nullptr);
        d.freeSlot(SamplerBinding, s.slot);
    });
    d.collect();
    return std::nullopt;
}

std::optional<Error> Device::destroy(PipelineHandle h) {
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    auto object = d.pipelines.take(h);
    if (!object)
        return stale("pipeline");
    d.defer(*object, [&d, p = object->pipeline] { d.vk.vkDestroyPipeline(d.device, p, nullptr); });
    d.collect();
    return std::nullopt;
}

Result<TextureDesc> Device::describe(TextureHandle h) const {
    std::shared_lock guard(impl_->lock);
    auto* t = impl_->textures.get(h);
    if (!t)
        return stale("texture");
    return TextureDesc{t->width, t->height, t->format, t->usage, t->label, t->mips, t->dimension, t->layers};
}

Result<std::uint32_t> Device::bindless(TextureHandle h) const {
    std::shared_lock guard(impl_->lock);
    auto* t = impl_->textures.get(h);
    if (!t)
        return stale("texture");
    if (t->slot == NoSlot)
        return Error{ErrorCode::InvalidValue, "texture", "texture '" + t->label + "' was not created with Sampled usage"};
    return t->slot;
}

Result<std::uint32_t> Device::bindless(SamplerHandle h) const {
    std::shared_lock guard(impl_->lock);
    auto* s = impl_->samplers.get(h);
    if (!s)
        return stale("sampler");
    return s->slot;
}

Result<std::uint32_t> Device::bindless(BufferHandle h) const {
    std::shared_lock guard(impl_->lock);
    auto* b = impl_->buffers.get(h);
    if (!b)
        return stale("buffer");
    if (b->slot == NoSlot)
        return Error{ErrorCode::InvalidValue, "buffer", "buffer '" + b->label + "' was not created with Storage usage"};
    return b->slot;
}

namespace {
Timeline pendingFor(const Tracking& t) {
    Timeline values = t.lastUse;
    if (t.ready.value)
        values[t.ready.slot] = std::max(values[t.ready.slot], t.ready.value);
    return values;
}
}

std::optional<Error> Device::write(BufferHandle h, std::span<const std::byte> bytes, std::uint64_t offset) {
    auto& d = *impl_;
    Timeline pending;
    {
        std::shared_lock guard(d.lock);
        BufferObject* b = d.buffers.get(h);
        if (!b)
            return stale("buffer");
        if (b->memory != Memory::Upload || !b->mapped)
            return Error{ErrorCode::InvalidValue, "buffer", "only Upload buffers can be written directly; use upload for device buffers"};
        if (offset > b->size || bytes.size() > b->size - offset)
            return Error{ErrorCode::OutOfRange, "buffer",
                         "write of " + std::to_string(bytes.size()) + " bytes at " + std::to_string(offset) + " exceeds " + std::to_string(b->size)};
        pending = pendingFor(*b);
    }
    if (auto e = d.waitFor(pending))
        return e;
    std::shared_lock guard(d.lock);
    BufferObject* b = d.buffers.get(h);
    if (!b)
        return stale("buffer");
    std::memcpy(static_cast<std::byte*>(b->mapped) + offset, bytes.data(), bytes.size());
    vmaFlushAllocation(d.allocator, b->allocation, offset, bytes.size());
    return std::nullopt;
}

Result<std::vector<std::byte>> Device::read(BufferHandle h) {
    auto& d = *impl_;
    Timeline pending;
    {
        std::unique_lock guard(d.lock);
        BufferObject* b = d.buffers.get(h);
        if (!b)
            return stale("buffer");
        if (!b->mapped)
            return Error{ErrorCode::InvalidValue, "buffer", "only Upload and Readback buffers can be read directly"};
        pending = pendingFor(*b);
    }
    if (auto e = d.waitFor(pending))
        return *e;
    std::shared_lock guard(d.lock);
    BufferObject* b = d.buffers.get(h);
    if (!b)
        return stale("buffer");
    if (auto r = vmaInvalidateAllocation(d.allocator, b->allocation, 0, VK_WHOLE_SIZE); r != VK_SUCCESS)
        return vkError("buffer", "vmaInvalidateAllocation", r);
    std::vector<std::byte> out(b->size);
    std::memcpy(out.data(), b->mapped, b->size);
    return out;
}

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

std::vector<MemoryHeap> Device::memory() const {
    auto& d = *impl_;
    VkPhysicalDeviceMemoryProperties props;
    d.instance->vki.vkGetPhysicalDeviceMemoryProperties(d.physical, &props);
    std::vector<VmaBudget> budgets(props.memoryHeapCount);
    vmaGetHeapBudgets(d.allocator, budgets.data());
    std::vector<MemoryHeap> heaps;
    for (std::uint32_t i = 0; i < props.memoryHeapCount; ++i) {
        MemoryHeap h;
        h.size = props.memoryHeaps[i].size;
        h.budget = budgets[i].budget;
        h.usage = budgets[i].usage;
        h.allocated = budgets[i].statistics.allocationBytes;
        h.deviceLocal = props.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
        heaps.push_back(h);
    }
    return heaps;
}

DeviceStats Device::stats() const {
    auto& d = *impl_;
    std::shared_lock guard(d.lock);
    DeviceStats s;
    s.buffers = d.buffers.count;
    s.textures = d.textures.count;
    s.pipelines = d.pipelines.count;
    s.samplers = d.samplers.count;
    s.pendingReleases = static_cast<std::uint32_t>(d.garbage.size());
    s.ringSize = d.ring.size;
    for (auto& r : d.ring.regions)
        s.ringUsed += r.end - r.begin;
    s.uploadedBytes = d.uploadedBytes;
    s.pipelineCacheLoaded = d.cacheLoaded;
    return s;
}

Result<std::vector<StageTime>> Device::stageTimes(Ticket t) {
    auto& d = *impl_;
    if (!d.stageTiming)
        return Error{ErrorCode::InvalidValue, "gpu.stages", "enable DeviceOptions::stageTiming first"};
    if (auto error = wait(t)) return *error;
    const auto v = d.resolve(t);
    std::shared_lock guard(d.lock);
    auto it = d.stages.find(std::uint64_t{v.slot} << 56 | v.value);
    if (it == d.stages.end())
        return Error{ErrorCode::InvalidValue, "gpu.stages", "no stage intervals or expired ticket"};
    auto result = it->second;
    if (auto* stages = std::get_if<std::vector<StageTime>>(&result))
        std::stable_sort(stages->begin(), stages->end(), [](const auto& a, const auto& b) { return a.list < b.list; });
    return result;
}

Result<double> Device::gpuTime(Ticket t) {
    auto& d = *impl_;
    if (!d.timing)
        return Error{ErrorCode::InvalidValue, "gpu.timing", "the device was created without DeviceOptions::timing"};
    QueueValue v = d.resolve(t);
    std::uint32_t first;
    {
        std::shared_lock guard(d.lock);
        auto it = d.timed.find(std::uint64_t{v.slot} << 56 | v.value);
        if (it == d.timed.end())
            return Error{ErrorCode::InvalidValue, "gpu.timing", "no timestamps for this ticket (too old, or a transfer submission)"};
        first = it->second;
    }
    if (auto e = wait(t))
        return *e;
    std::uint64_t stamps[2]{};
    if (VkResult r = d.vk.vkGetQueryPoolResults(d.device, d.queries, first, 2, sizeof stamps, stamps, sizeof(std::uint64_t),
                                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
        r != VK_SUCCESS)
        return vkError("gpu.timing", "vkGetQueryPoolResults", r);
    std::uint32_t bits = d.queues[v.slot].timestampBits;
    std::uint64_t mask = bits >= 64 ? ~0ull : (1ull << bits) - 1;
    std::uint64_t ticks = (stamps[1] - stamps[0]) & mask;
    return static_cast<double>(ticks) * d.limits.timestampPeriod / 1.0e6;
}
}
