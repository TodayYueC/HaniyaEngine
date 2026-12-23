#pragma once
// The Vulkan objects behind haniya_gpu, for code that uses Vulkan itself, such as native extensions. Without Vulkan's types:
// handles are pointers or 64-bit numbers to cast, and enumerations their numbers.
#include <haniya/gpu/Gpu.hpp>

#include <functional>

namespace haniya::gpu {
struct NativeQueue {
    void* queue = nullptr;
    std::uint32_t family = 0;
};
struct NativeDevice {
    void *instance = nullptr, *physical = nullptr, *device = nullptr;
    void (*instanceProc)() = nullptr;  // PFN_vkGetInstanceProcAddr
    void (*deviceProc)() = nullptr;    // PFN_vkGetDeviceProcAddr
    NativeQueue graphics, compute, transfer;
    std::uint64_t tableLayout = 0, table = 0;  // Descriptor set 0 of every pipeline; see Device::bindless.
};
struct NativeBuffer {
    std::uint64_t buffer = 0, size = 0, address = 0;  // The address of one with Storage usage.
    std::uint32_t slot = UINT32_MAX;
};
struct NativeTexture {
    std::uint64_t image = 0, view = 0;  // The view of everything.
    std::uint32_t format = 0, slot = UINT32_MAX;
};

NativeDevice native(const Device& device);
Result<NativeBuffer> native(const Device& device, BufferHandle buffer);
Result<NativeTexture> native(const Device& device, TextureHandle texture);
// The view of one level and layer that a storage image is written through, or a render target drawn into.
Result<std::uint64_t> nativeView(Device& device, TextureHandle texture, std::uint32_t mip, std::uint32_t layer, bool storage);

// Lets `record` add commands of its own to the list (a VkCommandBuffer), inside or outside of a pass. Whatever it binds, the
// list goes on as after beginPass, or as new.
std::optional<Error> record(CommandList& list, const std::function<std::optional<Error>(void* commands)>& record);
// Runs when the GPU is done with the list, at the latest in Device::waitIdle; at once when the list is dropped. It must not
// call the device.
void later(CommandList& list, std::function<void()> run);
// Around submissions of others to the queues.
void lockQueues(Device& device);
void unlockQueues(Device& device);
}  // namespace haniya::gpu
