// Hardware ray tracing and wireframes for a game: two things the engine leaves to extensions. "rays" keeps the acceleration
// structures of everything in the scene and writes where they are into a buffer, so that the game's own Slang shaders trace
// rays through them. "wires" draws the triangles of what MeshInstance.layers selects, with a pipeline of its own.
#include "HardwareRays.hpp"

namespace {
struct State {
    Rays* tracing = nullptr;
    Wires* drawing = nullptr;
};  // One for every registration: a replay runs a second game beside the first.

State& of(void* s) { return *static_cast<State*>(s); }

const char* const rayExtensions[] = {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME, nullptr};
const HaniyaVulkanFeature rayFeatures[] = {
    HANIYA_VULKAN_FEATURE(VkPhysicalDeviceAccelerationStructureFeaturesKHR, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, accelerationStructure),
    HANIYA_VULKAN_FEATURE(VkPhysicalDeviceRayQueryFeaturesKHR, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, rayQuery),
    HANIYA_VULKAN_FEATURE(VkPhysicalDeviceFeatures2, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, features.shaderInt64)};  // The shader holds the address in one.
const HaniyaVulkanFeature wireFeatures[] = {HANIYA_VULKAN_FEATURE(VkPhysicalDeviceFeatures2, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, features.fillModeNonSolid)};

const HaniyaVulkanDesc parts[] = {
    {sizeof(HaniyaVulkanDesc), "rays", rayExtensions, rayFeatures, 3, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, 0,
     [](void* s, const HaniyaVulkanDevice* device, HaniyaExtError* err) { return guarded(err, [&] { of(s).tracing = startRays(*device); }); },
     [](void* s) { stopRays(std::exchange(of(s).tracing, nullptr)); },
     [](void* s, const HaniyaVulkanPass* pass, HaniyaExtError* err) { return guarded(err, [&] { recordRays(*of(s).tracing, *pass); }); },
     [](void*, const char*) {}},  // The game asks ctx.input.nativeProblem("rays").
    {sizeof(HaniyaVulkanDesc), "wires", nullptr, wireFeatures, 1, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 0,
     [](void* s, const HaniyaVulkanDevice* device, HaniyaExtError* err) { return guarded(err, [&] { of(s).drawing = startWires(*device); }); },
     [](void* s) { stopWires(std::exchange(of(s).drawing, nullptr)); },
     [](void* s, const HaniyaVulkanPass* pass, HaniyaExtError* err) { return guarded(err, [&] { recordWires(*of(s).drawing, *pass); }); }, nullptr}};
}  // namespace

extern "C" HANIYA_EXT_EXPORT const HaniyaVulkanDesc* haniya_extension_vulkan(uint32_t* count) {
    *count = 2;
    return parts;
}

extern "C" HANIYA_EXT_EXPORT int32_t haniya_extension_register(const HaniyaHostApi* api, HaniyaExtensionDesc* out, HaniyaExtError* err) {
    haniya::ext::Host host(api);
    if (!host.valid()) return haniya::ext::fail(err, HANIYA_EXT_UNSUPPORTED, "another version of the engine");
    *out = {sizeof(HaniyaExtensionDesc), "hardware_rays", "1.0.0", "MIT", new State};
    return HANIYA_EXT_OK;
}

extern "C" HANIYA_EXT_EXPORT void haniya_extension_unregister(void* s) { delete static_cast<State*>(s); }
