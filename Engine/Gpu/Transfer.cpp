// Uploads through the persistently mapped ring, and texture readback.
#include "Internal.hpp"
#include "Profile.hpp"

#include <algorithm>
#include <cstring>

namespace haniya::gpu {
using namespace detail;

namespace {
// Barriers recorded by upload batches, valid on transfer-only queues: shader stages are not named;
// the semaphore (or the next submission's memory barrier) carries visibility to shaders.
void uploadBarrier(const VolkDeviceTable& vk, VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    if (from == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        b.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    } else {
        b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? VK_ACCESS_2_NONE : VK_ACCESS_2_MEMORY_WRITE_BIT;
    }
    if (to == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        b.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    } else {
        b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.dstAccessMask = VK_ACCESS_2_NONE;
    }
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vk.vkCmdPipelineBarrier2(cmd, &dep);
}
}

void detail::copyRegion(const VolkDeviceTable& vk, VkCommandBuffer cmd, const TextureObject& src, VkBuffer dst, const TextureRegion& region) {
    const bool volume = src.dimension == TextureDimension::Tex3D;
    VkBufferImageCopy copy{};
    const VkImageAspectFlags aspect = isDepth(src.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource = {aspect, region.mip, volume ? 0 : region.layer, 1};
    copy.imageOffset = {std::int32_t(region.x), std::int32_t(region.y), volume ? std::int32_t(region.layer) : 0};
    copy.imageExtent = {region.width, region.height, 1};
    vk.vkCmdCopyImageToBuffer(cmd, src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, 1, &copy);
    copiedForHost(vk, cmd, dst);
}

void detail::copiedForHost(const VolkDeviceTable& vk, VkCommandBuffer cmd, VkBuffer buffer) {
    VkBufferMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = buffer;
    barrier.size = VK_WHOLE_SIZE;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.bufferMemoryBarrierCount = 1;
    dep.pBufferMemoryBarriers = &barrier;
    vk.vkCmdPipelineBarrier2(cmd, &dep);
}

// Upload ring: a persistently mapped buffer used first-in first-out. Regions are reclaimed when
// the batch that copied out of them has completed; a full ring submits the pending batch and
// waits for the oldest region.
std::optional<Error> Device::Impl::openBatch() {
    if (batch.open)
        return std::nullopt;
    std::uint8_t slot = slotOf[static_cast<int>(Queue::Transfer)];
    batch.pool = takePool(queues[slot].family);
    if (!batch.pool.pool)
        return Error{ErrorCode::GpuFailure, "gpu.upload", "vkCreateCommandPool failed"};
    batch.cmd = nextBuffer(batch.pool);
    if (!batch.cmd) {
        giveBack(std::move(batch.pool));
        batch = {};
        return Error{ErrorCode::GpuFailure, "gpu.upload", "vkAllocateCommandBuffers failed"};
    }
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.vkBeginCommandBuffer(batch.cmd, &begin);
    memoryBarrier(vk, batch.cmd);  // after earlier work on the same queue
    batch.waits = {};
    batch.open = true;
    return std::nullopt;
}

Result<std::uint64_t> Device::Impl::ringAllocate(std::uint64_t bytes, std::uint64_t align) {
    if (bytes > ring.size)
        return Error{ErrorCode::OutOfRange, "gpu.upload", "a piece of " + std::to_string(bytes) + " bytes exceeds the upload ring"};
    for (;;) {
        while (!ring.regions.empty() && ring.regions.front().when.value != 0 && reached(ring.regions.front().when))
            ring.regions.pop_front();
        if (ring.regions.empty())
            ring.head = 0;
        std::uint64_t first = ring.regions.empty() ? 0 : ring.regions.front().begin;
        bool wrapped = !ring.regions.empty() && ring.head <= first;
        std::uint64_t at = alignUp(ring.head, align);
        bool fits = false;
        if (!wrapped) {
            if (at + bytes <= ring.size)
                fits = true;
            else if (bytes <= first) {
                at = 0;
                fits = true;
            }
        } else if (at + bytes <= first) {
            fits = true;
        }
        if (fits) {
            ring.regions.push_back({at, at + bytes, {slotOf[static_cast<int>(Queue::Transfer)], 0}});
            ring.head = at + bytes;
            return at;
        }
        // Full: submit the pending batch if it holds the oldest region, then wait for that region.
        if (ring.regions.front().when.value == 0) {
            auto flushed = flushBatch();
            if (auto* e = std::get_if<Error>(&flushed))
                return *e;
        }
        Timeline values{};
        values[ring.regions.front().when.slot] = ring.regions.front().when.value;
        if (auto e = waitFor(values))
            return *e;
    }
}

Result<QueueValue> Device::Impl::flushBatch() {
    std::uint8_t slot = slotOf[static_cast<int>(Queue::Transfer)];
    auto& q = queues[slot];
    if (!batch.open)
        return QueueValue{slot, q.submitted};
    HANIYA_ZONE("gpu.upload.flush");
    vk.vkEndCommandBuffer(batch.cmd);
    std::vector<VkSemaphoreSubmitInfo> waitInfos;
    for (std::size_t i = 0; i < QueueSlots; ++i)
        if (batch.waits[i] && i != slot)
            waitInfos.push_back({VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, queues[i].timeline, batch.waits[i], VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0});
    VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, q.timeline, q.submitted + 1, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0};
    VkCommandBufferSubmitInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, batch.cmd, 0};
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.waitSemaphoreInfoCount = static_cast<std::uint32_t>(waitInfos.size());
    submit.pWaitSemaphoreInfos = waitInfos.data();
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &cmd;
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos = &signal;
    VkResult r = vk.vkQueueSubmit2(q.queue, 1, &submit, VK_NULL_HANDLE);
    if (r != VK_SUCCESS) {
        giveBack(std::move(batch.pool));
        batch = {};
        while (!ring.regions.empty() && ring.regions.back().when.value == 0)
            ring.regions.pop_back();
        ring.head = ring.regions.empty() ? 0 : ring.regions.back().end;
        return vkError("gpu.upload", "vkQueueSubmit2", r);
    }
    std::uint64_t value = ++q.submitted;
    for (auto& region : ring.regions)
        if (region.when.value == 0)
            region.when = {slot, value};
    retired.push_back({{slot, value}, std::move(batch.pool)});
    batch = {};
    return QueueValue{slot, value};
}

Result<QueueValue> Device::Impl::uploadBuffer(BufferObject& b, std::span<const std::byte> bytes, std::uint64_t offset) {
    if (b.memory != Memory::Device)
        return Error{ErrorCode::InvalidValue, "gpu.upload", "buffer '" + b.label + "' is host-visible; write it directly"};
    if (offset > b.size || bytes.size() > b.size - offset)
        return Error{ErrorCode::OutOfRange, "gpu.upload",
                     "upload of " + std::to_string(bytes.size()) + " bytes at " + std::to_string(offset) + " exceeds buffer '" + b.label +
                         "' (" + std::to_string(b.size) + ")"};
    std::uint8_t slot = slotOf[static_cast<int>(Queue::Transfer)];
    if (bytes.empty())
        return b.ready;
    std::uint64_t piece = std::max<std::uint64_t>(ring.size / 4, 1);
    for (std::uint64_t done = 0; done < bytes.size();) {
        std::uint64_t n = std::min<std::uint64_t>(bytes.size() - done, piece);
        auto at = ringAllocate(n, 16);
        if (auto* e = std::get_if<Error>(&at))
            return *e;
        if (auto e = openBatch())
            return *e;
        if (done == 0 && b.ready.slot == slot && b.ready.value == queues[slot].submitted + 1) {
            VkMemoryBarrier2 wb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            wb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            wb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            wb.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            wb.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dep.memoryBarrierCount = 1;
            dep.pMemoryBarriers = &wb;
            vk.vkCmdPipelineBarrier2(batch.cmd, &dep);
        }
        for (std::size_t i = 0; i < QueueSlots; ++i)
            if (i != slot)
                batch.waits[i] = std::max(batch.waits[i], b.lastUse[i]);
        std::uint64_t to = std::get<std::uint64_t>(at);
        std::memcpy(ring.mapped + to, bytes.data() + done, n);
        vmaFlushAllocation(allocator, ring.allocation, to, n);
        VkBufferCopy region{to, offset + done, n};
        vk.vkCmdCopyBuffer(batch.cmd, ring.buffer, b.buffer, 1, &region);
        done += n;
    }
    uploadedBytes += bytes.size();
    b.ready = {slot, queues[slot].submitted + 1};
    return b.ready;
}

Result<QueueValue> Device::Impl::uploadTexture(TextureObject& t, std::span<const std::byte> pixels, std::uint32_t mip,
                                               std::uint32_t x0, std::uint32_t y0, std::uint32_t w, std::uint32_t h,
                                               std::uint32_t layer) {
    auto where = "texture." + t.label;
    if (!(t.usage & CopyDestination))
        return Error{ErrorCode::InvalidValue, where, "texture '" + t.label + "' lacks CopyDestination usage"};
    if (isDepth(t.format))
        return Error{ErrorCode::Unsupported, where, "depth textures cannot be uploaded"};
    if (mip >= t.mips)
        return Error{ErrorCode::OutOfRange, where, "mip " + std::to_string(mip) + " of a texture with " + std::to_string(t.mips) + " levels"};
    const bool volume = t.dimension == TextureDimension::Tex3D;
    if (layer >= (volume ? std::max(1u, t.layers >> mip) : t.layers))
        return Error{ErrorCode::OutOfRange, where, "layer " + std::to_string(layer) + " of a texture with " + std::to_string(t.layers) + " layers"};
    std::uint32_t width = std::max(1u, t.width >> mip), height = std::max(1u, t.height >> mip);
    if (w) {
        if (x0 >= width || y0 >= height || w > width - x0 || h > height - y0)
            return Error{ErrorCode::OutOfRange, where, "patch exceeds texture dimensions"};
        if (t.layout == VK_IMAGE_LAYOUT_UNDEFINED || pixels.size() > ring.size / 2)
            return Error{ErrorCode::Unsupported, where, "patch requires an initialized texture and a single upload piece"};
        width = w;
        height = h;
    }
    // Rows are those of blocks, which reach over the edge of the image where its size is no multiple of theirs.
    const auto block = blockSize(t.format), lines = (height + block - 1) / block;
    if (w && block > 1)
        return Error{ErrorCode::Unsupported, where, "compressed textures are uploaded whole"};
    std::uint64_t row = std::uint64_t{(width + block - 1) / block} * bytesPerPixel(t.format);
    if (pixels.size() != row * lines)
        return Error{ErrorCode::OutOfRange, where,
                     "mip " + std::to_string(mip) + " is " + std::to_string(width) + "x" + std::to_string(height) + " (" + std::to_string(row * lines) +
                         " bytes), got " + std::to_string(pixels.size())};
    if (row > ring.size)
        return Error{ErrorCode::OutOfRange, where, "a row is larger than the upload ring"};
    std::uint8_t slot = slotOf[static_cast<int>(Queue::Transfer)];
    // A patch is atomic. Reserve up to half the ring for it, keeping the default
    // 8 MiB patch capacity even on the smaller ring. Full mips still stream in quarters.
    const auto rowsPerPiece = w ? lines : static_cast<std::uint32_t>(std::max<std::uint64_t>(1, (ring.size / 4) / row));
    VkCommandBuffer transitioned = VK_NULL_HANDLE;
    for (std::uint32_t y = 0; y < lines;) {
        std::uint32_t rows = std::min(rowsPerPiece, lines - y);
        auto at = ringAllocate(row * rows, 16);
        if (auto* e = std::get_if<Error>(&at))
            return *e;
        if (auto e = openBatch())
            return *e;
        for (std::size_t i = 0; i < QueueSlots; ++i)
            if (i != slot)
                batch.waits[i] = std::max(batch.waits[i], t.lastUse[i]);
        if (transitioned != batch.cmd) {
            uploadBarrier(vk, batch.cmd, t.image, t.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            t.layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            transitioned = batch.cmd;
        }
        std::uint64_t to = std::get<std::uint64_t>(at);
        std::memcpy(ring.mapped + to, pixels.data() + row * y, row * rows);
        vmaFlushAllocation(allocator, ring.allocation, to, row * rows);
        VkBufferImageCopy region{};
        region.bufferOffset = to;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, volume ? 0u : layer, 1};
        region.imageOffset = {static_cast<std::int32_t>(x0), static_cast<std::int32_t>(y0 + y * block), volume ? static_cast<std::int32_t>(layer) : 0};
        region.imageExtent = {width, std::min(rows * block, height - y * block), 1};
        vk.vkCmdCopyBufferToImage(batch.cmd, ring.buffer, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        y += rows;
    }
    if (t.usage & Sampled) {
        uploadBarrier(vk, batch.cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        t.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    } else if (t.usage & StorageImage) {
        uploadBarrier(vk, batch.cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
        t.layout = VK_IMAGE_LAYOUT_GENERAL;
    }
    uploadedBytes += pixels.size();
    t.ready = {slot, queues[slot].submitted + 1};
    return t.ready;
}

Result<Ticket> Device::upload(BufferHandle h, std::span<const std::byte> bytes, std::uint64_t offset) {
    HANIYA_ZONE("gpu.upload");
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    BufferObject* b = d.buffers.get(h);
    if (!b)
        return stale("gpu.upload", "buffer");
    auto landed = d.uploadBuffer(*b, bytes, offset);
    if (auto* e = std::get_if<Error>(&landed))
        return *e;
    return d.ticket(std::get<QueueValue>(landed));
}

Result<Ticket> Device::upload(TextureHandle h, std::span<const std::byte> pixels, std::uint32_t mip, std::uint32_t layer) {
    HANIYA_ZONE("gpu.upload");
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    TextureObject* t = d.textures.get(h);
    if (!t)
        return stale("gpu.upload", "texture");
    if (!t->allocation)
        return Error{ErrorCode::InvalidValue, "gpu.upload", "swapchain images cannot be uploaded"};
    auto landed = d.uploadTexture(*t, pixels, mip, 0, 0, 0, 0, layer);
    if (auto* e = std::get_if<Error>(&landed))
        return *e;
    return d.ticket(std::get<QueueValue>(landed));
}

Result<Ticket> Device::uploadRegion(TextureHandle h, std::uint32_t x, std::uint32_t y, std::uint32_t width,
                                     std::uint32_t height, std::span<const std::byte> pixels) {
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    auto* t = d.textures.get(h);
    if (!t) return stale("gpu.upload", "texture");
    if (!t->allocation || !width || !height)
        return Error{ErrorCode::InvalidValue, "gpu.upload", "a nonempty patch of an owned texture is required"};
    auto landed = d.uploadTexture(*t, pixels, 0, x, y, width, height);
    if (auto* e = std::get_if<Error>(&landed)) return *e;
    return d.ticket(std::get<QueueValue>(landed));
}

Result<Ticket> Device::flush() {
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    auto flushed = d.flushBatch();
    if (auto* e = std::get_if<Error>(&flushed))
        return *e;
    return d.ticket(std::get<QueueValue>(flushed));
}
Result<std::vector<std::uint8_t>> Device::read(TextureHandle h) {
    auto& d = *impl_;
    std::uint32_t width, height;
    Format format;
    {
        std::shared_lock guard(d.lock);
        TextureObject* t = d.textures.get(h);
        if (!t)
            return Error{ErrorCode::StaleHandle, "texture", "texture handle is stale, foreign or already destroyed"};
        if (!(t->usage & CopySource))
            return Error{ErrorCode::InvalidValue, "texture", "texture was not created with CopySource usage"};
        if (isDepth(t->format) || blockSize(t->format) > 1 || t->layers != 1)
            return Error{ErrorCode::Unsupported, "texture", std::string("read does not support ") + formatName(t->format)};
        width = t->width;
        height = t->height;
        format = t->format;
    }
    std::uint64_t bytes = std::uint64_t{width} * height * bytesPerPixel(format);
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = bytes;
    info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer buffer;
    VmaAllocation memory;
    VmaAllocationInfo mapped{};
    if (VkResult r = vmaCreateBuffer(d.allocator, &info, &alloc, &buffer, &memory, &mapped); r != VK_SUCCESS)
        return vkError("texture", "vmaCreateBuffer (readback)", r);
    auto list = commands(Queue::Graphics);
    {
        std::shared_lock guard(d.lock);
        auto& s = *list.impl_;
        TextureObject* t = d.textures.get(h);
        if (!t)
            s.fail(stale("texture", "source texture"));
        else if (!s.error && s.reference(Kind::Texture, h.index, h.generation, "texture")) {
            s.transition(h, *t, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            copyRegion(d.vk, s.cmd, *t, buffer, {0, 0, 0, 0, t->width, t->height});
        }
    }
    auto submitted = submit(std::move(list));
    std::optional<Error> error;
    if (auto* e = std::get_if<Error>(&submitted))
        error = *e;
    else
        error = wait(std::get<Ticket>(submitted));
    if (error) {
        vmaDestroyBuffer(d.allocator, buffer, memory);
        return *error;
    }
    vmaInvalidateAllocation(d.allocator, memory, 0, VK_WHOLE_SIZE);
    std::vector<std::uint8_t> pixels(bytes);
    std::memcpy(pixels.data(), mapped.pMappedData, bytes);
    vmaDestroyBuffer(d.allocator, buffer, memory);
    if (format == Format::BGRA8Unorm || format == Format::BGRA8Srgb)
        for (std::size_t i = 0; i < pixels.size(); i += 4)
            std::swap(pixels[i], pixels[i + 2]);
    return pixels;
}
}
