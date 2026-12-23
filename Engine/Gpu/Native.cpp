// Hands out the Vulkan objects of haniya_gpu, see Native.hpp.
#include <haniya/gpu/Native.hpp>
#include "Internal.hpp"

#include <algorithm>

namespace haniya::gpu {
namespace detail {
template<class T> std::uint64_t number(T handle) { return (std::uint64_t)handle; }  // A pointer or already a number.
}
using namespace detail;

NativeDevice native(const Device& device) {
    auto& d = NativeAccess::device(device);
    const auto queue = [&](Queue q) {
        const auto& state = d.queues[d.slotOf[static_cast<int>(q)]];
        return NativeQueue{state.queue, state.family};
    };
    return {d.instance->instance, d.physical, d.device, reinterpret_cast<void (*)()>(d.instance->gipa), reinterpret_cast<void (*)()>(d.instance->vki.vkGetDeviceProcAddr),
            queue(Queue::Graphics), queue(Queue::Compute), queue(Queue::Transfer), number(d.setLayout), number(d.set)};
}

Result<NativeBuffer> native(const Device& device, BufferHandle handle) {
    auto& d = NativeAccess::device(device);
    std::shared_lock guard(d.lock);
    const auto* b = d.buffers.get(handle);
    if (!b) return stale("gpu.native", "buffer");
    NativeBuffer out{number(b->buffer), b->size, 0, b->slot};
    if (b->usage & Storage) {
        VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        info.buffer = b->buffer;
        out.address = d.vk.vkGetBufferDeviceAddress(d.device, &info);
    }
    return out;
}

Result<NativeTexture> native(const Device& device, TextureHandle handle) {
    auto& d = NativeAccess::device(device);
    std::shared_lock guard(d.lock);
    const auto* t = d.textures.get(handle);
    if (!t) return stale("gpu.native", "texture");
    return NativeTexture{number(t->image), number(t->view), static_cast<std::uint32_t>(toVk(t->format)), t->slot};
}

Result<std::uint64_t> nativeView(Device& device, TextureHandle texture, std::uint32_t mip, std::uint32_t layer, bool storage) {
    auto& d = NativeAccess::device(device);
    if (storage) {
        auto slot = device.storageBindless(texture, mip, layer);
        if (auto* error = std::get_if<Error>(&slot)) return *error;
        std::shared_lock guard(d.lock);
        const auto& views = d.textures.get(texture)->storageViews;
        return number(std::ranges::find(views, std::get<std::uint32_t>(slot), &StorageView::slot)->view);
    }
    auto view = d.targetView(texture, mip, layer, "gpu.native");
    if (auto* error = std::get_if<Error>(&view)) return *error;
    return number(std::get<VkImageView>(view));
}

std::optional<Error> record(CommandList& list, const std::function<std::optional<Error>(void* commands)>& record) {
    auto& s = *NativeAccess::commands(list);
    if (s.error) return s.error;
    if (auto error = record(s.cmd)) return error;
    auto& d = *s.device;
    std::shared_lock guard(d.lock);
    for (const auto point : {VK_PIPELINE_BIND_POINT_GRAPHICS, VK_PIPELINE_BIND_POINT_COMPUTE})
        if (d.queues[s.slot].graphics || point == VK_PIPELINE_BIND_POINT_COMPUTE)
            d.vk.vkCmdBindDescriptorSets(s.cmd, point, d.layout, 0, 1, &d.set, 0, nullptr);
    s.hasPipeline = false;
    return {};
}

void later(CommandList& list, std::function<void()> run) { NativeAccess::commands(list)->after.push_back(std::move(run)); }
void lockQueues(Device& device) { NativeAccess::device(device).lock.lock(); }
void unlockQueues(Device& device) { NativeAccess::device(device).lock.unlock(); }
}  // namespace haniya::gpu
