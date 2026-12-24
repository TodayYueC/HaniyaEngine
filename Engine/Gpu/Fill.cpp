// First contents of resources, written from any thread. Unlike the upload ring this holds up nobody: the data go
// through memory of their own, and the device is locked only while a queue takes the copies.
#include "Internal.hpp"
#include "Profile.hpp"

#include <algorithm>
#include <cstring>

namespace haniya::gpu {
using namespace detail;

namespace {
// Frames come between two pieces, on adapters whose only queue draws as well.
constexpr std::uint64_t pieceBytes = 16ull << 20;

class Filling {
public:
    explicit Filling(Device::Impl& device) : d(device), slot(d.slotOf[static_cast<int>(Queue::Transfer)]) {}
    Filling(const Filling&) = delete;
    ~Filling() {
        if (cmd) d.giveBack(std::move(pool));
        if (buffer) vmaDestroyBuffer(d.allocator, buffer, allocation);
    }
    std::optional<Error> open(std::uint64_t most) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = most;
        info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO;
        alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo at{};
        if (VkResult r = vmaCreateBuffer(d.allocator, &info, &alloc, &buffer, &allocation, &at); r != VK_SUCCESS) return vkError("gpu.fill", "vmaCreateBuffer", r);
        mapped = static_cast<std::byte*>(at.pMappedData);
        size = most;
        return {};
    }
    // Room for so many bytes in the present piece, after running a full one. The commands that use them follow at once.
    Result<std::uint64_t> take(std::uint64_t bytes) {
        used = alignUp(used, 16);
        if (used + bytes > size)
            if (auto e = run()) return *e;
        if (!cmd) {
            pool = d.takePool(d.queues[slot].family);
            if (!pool.pool) return Error{ErrorCode::GpuFailure, "gpu.fill", "vkCreateCommandPool failed"};
            cmd = d.nextBuffer(pool);
            if (!cmd) {
                d.giveBack(std::move(pool));
                return Error{ErrorCode::GpuFailure, "gpu.fill", "vkAllocateCommandBuffers failed"};
            }
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            d.vk.vkBeginCommandBuffer(cmd, &begin);
        }
        const auto at = used;
        used += bytes;
        return at;
    }
    // Submits what was recorded and waits until the adapter has it.
    std::optional<Error> run() {
        if (!cmd) return {};
        vmaFlushAllocation(d.allocator, allocation, 0, used);
        d.vk.vkEndCommandBuffer(cmd);
        auto& q = d.queues[slot];
        {
            std::unique_lock guard(d.lock);
            // Objects in the open batch expect it to be the next one.
            if (auto flushed = d.flushBatch(); auto* e = std::get_if<Error>(&flushed)) return *e;
            VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, q.timeline, q.submitted + 1, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0};
            VkCommandBufferSubmitInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, cmd, 0};
            VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
            submit.commandBufferInfoCount = 1;
            submit.pCommandBufferInfos = &commands;
            submit.signalSemaphoreInfoCount = 1;
            submit.pSignalSemaphoreInfos = &signal;
            if (VkResult r = d.vk.vkQueueSubmit2(q.queue, 1, &submit, VK_NULL_HANDLE); r != VK_SUCCESS) return vkError("gpu.fill", "vkQueueSubmit2", r);
            landed = {slot, ++q.submitted};
        }
        Timeline values{};
        values[landed.slot] = landed.value;
        if (auto e = d.waitFor(values)) return e;
        d.giveBack(std::move(pool));
        cmd = VK_NULL_HANDLE;
        used = 0;
        return {};
    }

    Device::Impl& d;
    const std::uint8_t slot;
    CommandPool pool;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    std::byte* mapped = nullptr;
    std::uint64_t size = 0, used = 0;
    QueueValue landed;
};
}  // namespace

std::optional<Error> Device::fill(BufferHandle h, std::span<const std::byte> bytes) {
    HANIYA_ZONE("gpu.fill");
    auto& d = *impl_;
    VkBuffer to = VK_NULL_HANDLE;
    {
        std::shared_lock guard(d.lock);
        const auto* b = d.buffers.get(h);
        if (!b) return stale("gpu.fill", "buffer");
        if (b->memory != Memory::Device || bytes.empty() || bytes.size() > b->size)
            return Error{ErrorCode::InvalidValue, "gpu.fill", "buffer '" + b->label + "' does not take " + std::to_string(bytes.size()) + " bytes this way"};
        to = b->buffer;
    }
    Filling filling(d);
    if (auto e = filling.open(std::min<std::uint64_t>(bytes.size(), pieceBytes))) return e;
    for (std::uint64_t done = 0; done < bytes.size();) {
        const auto n = std::min<std::uint64_t>(bytes.size() - done, filling.size);
        auto at = filling.take(n);
        if (auto* e = std::get_if<Error>(&at)) return *e;
        const auto from = std::get<std::uint64_t>(at);
        std::memcpy(filling.mapped + from, bytes.data() + done, n);
        const VkBufferCopy region{from, done, n};
        d.vk.vkCmdCopyBuffer(filling.cmd, filling.buffer, to, 1, &region);
        done += n;
    }
    if (auto e = filling.run()) return e;
    std::unique_lock guard(d.lock);
    d.uploadedBytes += bytes.size();
    d.buffers.get(h)->ready = filling.landed;
    return {};
}

std::optional<Error> Device::fill(TextureHandle h, std::span<const TexturePixels> levels) {
    HANIYA_ZONE("gpu.fill");
    auto& d = *impl_;
    TextureObject t;  // What of it does not change.
    {
        std::shared_lock guard(d.lock);
        const auto* object = d.textures.get(h);
        if (!object) return stale("gpu.fill", "texture");
        if (!object->allocation || !(object->usage & CopyDestination) || isDepth(object->format) || object->layout != VK_IMAGE_LAYOUT_UNDEFINED || levels.empty())
            return Error{ErrorCode::InvalidValue, "gpu.fill", "only a new colour texture with CopyDestination usage takes its first contents this way"};
        t = *object;
    }
    const auto where = "texture." + t.label;
    const bool volume = t.dimension == TextureDimension::Tex3D;
    const auto block = blockSize(t.format);
    struct Shape { std::uint32_t width, height, lines; std::uint64_t row; };
    const auto shapeOf = [&](const TexturePixels& p) {
        const auto w = std::max(1u, t.width >> p.mip), height = std::max(1u, t.height >> p.mip);
        return Shape{w, height, (height + block - 1) / block, std::uint64_t{(w + block - 1) / block} * bytesPerPixel(t.format)};
    };
    std::uint64_t total = 0, widest = 0;
    for (const auto& p : levels) {
        if (p.mip >= t.mips || p.layer >= (volume ? std::max(1u, t.layers >> p.mip) : t.layers)) return Error{ErrorCode::OutOfRange, where, "no such level or layer"};
        const auto s = shapeOf(p);
        if (p.pixels.size() != s.row * s.lines)
            return Error{ErrorCode::OutOfRange, where, "level " + std::to_string(p.mip) + " takes " + std::to_string(s.row * s.lines) + " bytes, got " + std::to_string(p.pixels.size())};
        total += p.pixels.size() + 16;
        widest = std::max(widest, s.row);
    }
    Filling filling(d);
    if (auto e = filling.open(std::max(widest, std::min(total, pieceBytes)))) return e;
    const auto become = [&](VkImageLayout to) {
        uploadBarrier(d.vk, filling.cmd, t.image, t.layout, to);
        t.layout = to;
    };
    for (const auto& p : levels) {
        const auto s = shapeOf(p);
        const auto most = std::uint32_t(std::min<std::uint64_t>(s.lines, filling.size / s.row));
        for (std::uint32_t y = 0; y < s.lines;) {
            const auto rows = std::min(most, s.lines - y);
            auto at = filling.take(s.row * rows);
            if (auto* e = std::get_if<Error>(&at)) return *e;
            const auto from = std::get<std::uint64_t>(at);
            std::memcpy(filling.mapped + from, p.pixels.data() + s.row * y, s.row * rows);
            if (t.layout == VK_IMAGE_LAYOUT_UNDEFINED) become(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkBufferImageCopy region{};
            region.bufferOffset = from;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, p.mip, volume ? 0u : p.layer, 1};
            region.imageOffset = {0, std::int32_t(y * block), volume ? std::int32_t(p.layer) : 0};
            region.imageExtent = {s.width, std::min(rows * block, s.height - y * block), 1};
            d.vk.vkCmdCopyBufferToImage(filling.cmd, filling.buffer, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            y += rows;
        }
    }
    if (t.usage & Sampled) become(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    else if (t.usage & StorageImage) become(VK_IMAGE_LAYOUT_GENERAL);
    if (auto e = filling.run()) return e;
    std::unique_lock guard(d.lock);
    d.uploadedBytes += total;
    auto& object = *d.textures.get(h);
    object.layout = t.layout;
    object.ready = filling.landed;
    return {};
}
}  // namespace haniya::gpu
