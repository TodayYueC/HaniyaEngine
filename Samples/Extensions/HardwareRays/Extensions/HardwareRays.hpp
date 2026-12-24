#pragma once
// What the two halves of the extension share.
#include <haniya/ext.hpp>
#include <haniya/ext_vulkan.h>
#include <stdexcept>
#include <string>
#include <utility>

// Functions of the device, by their names.
#define FUNCTIONS(X) \
    X(vkAllocateMemory) X(vkBindBufferMemory) X(vkCreateBuffer) X(vkDestroyBuffer) X(vkFreeMemory) X(vkGetBufferDeviceAddress) X(vkGetBufferMemoryRequirements) \
    X(vkMapMemory) X(vkCmdPipelineBarrier2) X(vkCmdUpdateBuffer) X(vkCreateAccelerationStructureKHR) X(vkDestroyAccelerationStructureKHR) \
    X(vkCmdBuildAccelerationStructuresKHR) X(vkGetAccelerationStructureBuildSizesKHR) X(vkGetAccelerationStructureDeviceAddressKHR) \
    X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline) \
    X(vkCmdBindPipeline) X(vkCmdBindVertexBuffers2) X(vkCmdBindIndexBuffer) X(vkCmdPushConstants) X(vkCmdDrawIndexed)

struct Functions {
#define X(name) PFN_##name name{};
    FUNCTIONS(X)
#undef X
    explicit Functions(const HaniyaVulkanDevice& d) {
#define X(name) name = reinterpret_cast<PFN_##name>(d.get_device_proc(d.device, #name));
        FUNCTIONS(X)
#undef X
    }
};

inline void check(VkResult result, const char* what) {
    if (result != VK_SUCCESS) throw std::runtime_error(std::string(what) + " failed with VkResult " + std::to_string(result));
}
// No exception may leave the extension.
template<class Run> int32_t guarded(HaniyaExtError* err, Run run) {
    try {
        run();
        return HANIYA_EXT_OK;
    } catch (const std::exception& e) {
        return haniya::ext::fail(err, HANIYA_EXT_ERROR, e.what());
    }
}
// Asks one of the functions of a pass and throws what it answers instead.
template<class T, class Ask> T ask(Ask question) {
    char text[256]{};
    HaniyaExtError err{0, text, sizeof text};
    T out{};
    if (question(&out, &err) != HANIYA_EXT_OK) throw std::runtime_error(text);
    return out;
}

struct Rays;
struct Wires;
Rays* startRays(const HaniyaVulkanDevice& device);
void stopRays(Rays* rays);
void recordRays(Rays& rays, const HaniyaVulkanPass& pass);
Wires* startWires(const HaniyaVulkanDevice& device);
void stopWires(Wires* wires);
void recordWires(Wires& wires, const HaniyaVulkanPass& pass);
