// Vulkan device extensions and features beyond what the engine uses, for native extensions.
#include "Internal.hpp"

#include <algorithm>
#include <cstring>

namespace haniya::gpu {
namespace detail {
namespace {
// Structures whose features are part of the version structures the engine always chains; Vulkan allows only one of the two.
const char* laterHome(std::uint32_t type) {
    switch (type) {
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VARIABLE_POINTERS_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES: return "VkPhysicalDeviceVulkan11Features";
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_8BIT_STORAGE_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_INT64_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGELESS_FRAMEBUFFER_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_UNIFORM_BUFFER_STANDARD_LAYOUT_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_SUBGROUP_EXTENDED_TYPES_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SEPARATE_DEPTH_STENCIL_LAYOUTS_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES: return "VkPhysicalDeviceVulkan12Features";
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INLINE_UNIFORM_BLOCK_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIVATE_DATA_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TERMINATE_INVOCATION_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXTURE_COMPRESSION_ASTC_HDR_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ZERO_INITIALIZE_WORKGROUP_MEMORY_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES:
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES: return "VkPhysicalDeviceVulkan13Features";
    default: return nullptr;
    }
}
}  // namespace

FeatureChain::FeatureChain(const DeviceNeeds& needs, VkPhysicalDeviceFeatures2* into) : head_(into) {
    const auto add = [&](std::uint32_t type, std::uint32_t size) {
        auto& block = blocks_.emplace_back(size);
        auto* s = reinterpret_cast<VkBaseOutStructure*>(block.data());
        s->sType = static_cast<VkStructureType>(type);
        if (head_) {
            s->pNext = static_cast<VkBaseOutStructure*>(head_->pNext);
            head_->pNext = s;
        } else {
            head_ = reinterpret_cast<VkPhysicalDeviceFeatures2*>(s);
        }
    };
    if (!into) add(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, sizeof(VkPhysicalDeviceFeatures2));
    for (const auto& f : needs.features)
        if (!find(f.structure)) add(f.structure, f.size);
}

std::byte* FeatureChain::find(std::uint32_t type) {
    for (auto* s = reinterpret_cast<VkBaseOutStructure*>(head_); s; s = s->pNext)
        if (static_cast<std::uint32_t>(s->sType) == type) return reinterpret_cast<std::byte*>(s);
    return nullptr;
}

VkBool32& FeatureChain::at(const DeviceFeature& f) { return *reinterpret_cast<VkBool32*>(find(f.structure) + f.offset); }

Result<std::vector<std::string>> lacking(const VolkInstanceTable& vki, VkPhysicalDevice physical, const DeviceNeeds& needs) {
    std::vector<std::string> names;
    if (needs.extensions.empty() && needs.features.empty()) return names;
    for (std::size_t i = 0; i < needs.features.size(); ++i) {
        const auto& f = needs.features[i];
        if (const char* home = laterHome(f.structure))
            return Error{ErrorCode::InvalidValue, "gpu.feature", f.name + " is a feature of " + home + " by now; name it there"};
        if (f.offset < sizeof(VkBaseOutStructure) || f.offset % 4 || f.size > 65536 || f.offset + sizeof(VkBool32) > f.size ||
            std::any_of(needs.features.begin(), needs.features.begin() + i, [&](const auto& other) { return other.structure == f.structure && other.size != f.size; }))
            return Error{ErrorCode::InvalidValue, "gpu.feature", f.name + ": its size or offset is not that of the structure"};
    }
    std::uint32_t count = 0;
    vki.vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    vki.vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, available.data());
    for (const auto& name : needs.extensions)
        if (!hasExtension(available, name.c_str())) names.push_back(name);
    FeatureChain have(needs, nullptr);
    vki.vkGetPhysicalDeviceFeatures2(physical, have.head());
    for (const auto& f : needs.features)
        if (!have.at(f)) names.push_back(f.name);
    return names;
}
}  // namespace detail

const DeviceNeeds& Device::needs() const noexcept { return impl_->needs; }
}  // namespace haniya::gpu
