// Command recording, submission with automatic cross-list barriers, timeline synchronisation, the
// upload ring and readback for haniya_gpu's Vulkan back end.
#include "Internal.hpp"
#include "Dispatch.hpp"
#include "Profile.hpp"

#include <algorithm>
#include <cstring>

namespace haniya::gpu {
using namespace detail;

namespace {
Error stale(const std::string& where, const char* what) {
    return Error{ErrorCode::StaleHandle, where, std::string(what) + " handle is stale or destroyed"};
}

bool writable(VkImageLayout l) {
    return l == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL || l == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL || l == VK_IMAGE_LAYOUT_GENERAL;
}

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

Tracking* tracking(Device::Impl& d, Kind kind, std::uint32_t index, std::uint32_t generation) {
    switch (kind) {
    case Kind::Buffer: return d.buffers.get(index, generation);
    case Kind::Texture: return d.textures.get(index, generation);
    case Kind::Pipeline: return d.pipelines.get(index, generation);
    case Kind::Sampler: return d.samplers.get(index, generation);
    }
    return nullptr;
}

std::uint64_t key(Kind kind, std::uint32_t index) { return std::uint64_t{static_cast<std::uint8_t>(kind)} << 32 | index; }
}

// ---------------------------------------------------------------------------------------------
bool CommandList::Impl::reference(Kind kind, std::uint32_t index, std::uint32_t generation, const char* where) {
    auto [it, inserted] = refs.try_emplace(key(kind, index), generation);
    if (!inserted && it->second != generation) {
        fail(Error{ErrorCode::StaleHandle, where, std::string("a destroyed ") + kindText(kind) + " and its replacement are both used"});
        return false;
    }
    return true;
}

void CommandList::Impl::transition(TextureHandle h, TextureObject& t, VkImageLayout to) {
    auto it = textureAt.find(h.index);
    if (it == textureAt.end()) {
        textureAt.emplace(h.index, textures.size());
        textures.push_back({h.index, h.generation, to, to});
        return;
    }
    auto& use = textures[it->second];
    if (use.last == to && !writable(to))
        return;
    imageBarrier(device->vk, cmd, t.image, isDepth(t.format), use.last, to, false);
    use.last = to;
}

CommandList::Impl::~Impl() {
    if (!submitted && submission)
        submission->store(SubmissionState::Abandoned, std::memory_order_release);
    if (!device)
        return;
    if (pool.pool && !submitted)
        device->giveBack(std::move(pool));
    if (!owned.empty()) {
        std::unique_lock guard(device->lock);
        if (device->batch.open)
            (void)device->flushBatch();
        for (auto h : owned)
            if (device->buffers.get(h))
                device->releaseBuffer(h);
    }
    std::scoped_lock guard(device->poolLock);
    device->openLists.erase(serial);
}

CommandList::CommandList(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
CommandList::CommandList(CommandList&&) noexcept = default;
CommandList& CommandList::operator=(CommandList&&) noexcept = default;
CommandList::~CommandList() = default;

std::shared_ptr<const std::atomic<SubmissionState>> CommandList::submissionState() const {
    if (!impl_)
        return {};
    if (!impl_->submission)
        impl_->submission = std::make_shared<std::atomic<SubmissionState>>(SubmissionState::Recording);
    return impl_->submission;
}

CommandList Device::commands(Queue queue) {
    auto& d = *impl_;
    auto impl = std::make_unique<CommandList::Impl>();
    impl->device = &d;
    impl->queue = queue;
    impl->slot = d.slotOf[static_cast<int>(queue)];
    {
        std::scoped_lock guard(d.poolLock);
        impl->serial = d.nextSerial++;
        d.openLists.insert(impl->serial);
    }
    auto& q = d.queues[impl->slot];
    impl->pool = d.takePool(q.family);
    if (!impl->pool.pool) {
        impl->fail(Error{ErrorCode::GpuFailure, "gpu.commands", "vkCreateCommandPool failed"});
        return CommandList(std::move(impl));
    }
    impl->cmd = d.nextBuffer(impl->pool);
    if (!impl->cmd) {
        impl->fail(Error{ErrorCode::GpuFailure, "gpu.commands", "vkAllocateCommandBuffers failed"});
        return CommandList(std::move(impl));
    }
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    d.vk.vkBeginCommandBuffer(impl->cmd, &begin);
    if (queue != Queue::Transfer) {
        std::shared_lock guard(d.lock);
        if (q.graphics)
            d.vk.vkCmdBindDescriptorSets(impl->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, d.layout, 0, 1, &d.set, 0, nullptr);
        d.vk.vkCmdBindDescriptorSets(impl->cmd, VK_PIPELINE_BIND_POINT_COMPUTE, d.layout, 0, 1, &d.set, 0, nullptr);
    }
    return CommandList(std::move(impl));
}

void CommandList::beginPass(const RenderPass& pass) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (s.queue != Queue::Graphics)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.pass", std::string("render passes need a graphics list, not ") + queueName(s.queue)});
    if (s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.pass", "beginPass inside an open pass"});
    if (pass.colors.empty() && !pass.depth)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.pass", "a pass needs a colour or depth target"});
    std::shared_lock guard(s.device->lock);
    std::vector<VkRenderingAttachmentInfo> colors;
    s.passColors.clear();
    s.passDepth.reset();
    std::uint32_t width = 0, height = 0;
    auto size = [&](const TextureObject& t) -> bool {
        if (width == 0) {
            width = t.width;
            height = t.height;
            return true;
        }
        return t.width == width && t.height == height;
    };
    for (std::size_t i = 0; i < pass.colors.size(); ++i) {
        auto& target = pass.colors[i];
        auto where = "commands.pass.color" + std::to_string(i);
        TextureObject* t = s.device->textures.get(target.texture);
        if (!t)
            return s.fail(stale(where, "colour target"));
        if (!(t->usage & RenderTarget))
            return s.fail(Error{ErrorCode::InvalidValue, where, "texture is not a render target"});
        if (!size(*t))
            return s.fail(Error{ErrorCode::InvalidValue, where, "targets differ in size"});
        if (!s.reference(Kind::Texture, target.texture.index, target.texture.generation, "commands.pass"))
            return;
        s.transition(target.texture, *t, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = t->view;
        a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        a.loadOp = target.clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (target.clear)
            std::memcpy(a.clearValue.color.float32, target.clear->data(), sizeof(float) * 4);
        colors.push_back(a);
        s.passColors.push_back(t->format);
    }
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    if (pass.depth) {
        TextureObject* t = s.device->textures.get(pass.depth->texture);
        if (!t)
            return s.fail(stale("commands.pass.depth", "depth target"));
        if (!(t->usage & DepthTarget))
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pass.depth", "texture is not a depth target"});
        if (!size(*t))
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pass.depth", "targets differ in size"});
        if (!s.reference(Kind::Texture, pass.depth->texture.index, pass.depth->texture.generation, "commands.pass"))
            return;
        s.transition(pass.depth->texture, *t, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        depth.imageView = t->view;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth.loadOp = pass.depth->clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil.depth = pass.depth->clear.value_or(1.0f);
        s.passDepth = t->format;
    }
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = {{0, 0}, {width, height}};
    info.layerCount = 1;
    info.colorAttachmentCount = static_cast<std::uint32_t>(colors.size());
    info.pColorAttachments = colors.data();
    info.pDepthAttachment = pass.depth ? &depth : nullptr;
    auto& vk = s.device->vk;
    vk.vkCmdBeginRendering(s.cmd, &info);
    // Flip y so that +y is up in clip space, as in the engine's other back ends.
    VkViewport viewport{0, static_cast<float>(height), static_cast<float>(width), -static_cast<float>(height), 0.0f, 1.0f};
    VkRect2D scissor{{0, 0}, {width, height}};
    vk.vkCmdSetViewport(s.cmd, 0, 1, &viewport);
    vk.vkCmdSetScissor(s.cmd, 0, 1, &scissor);
    s.inPass = true;
    s.hasPipeline = false;
    s.passWidth = width;
    s.passHeight = height;
    s.passColorCount = static_cast<std::uint32_t>(colors.size());
    s.passHasDepth = pass.depth.has_value();
}

void CommandList::endPass() {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.pass", "endPass without beginPass"});
    s.device->vk.vkCmdEndRendering(s.cmd);
    s.inPass = false;
    s.hasPipeline = false;
}

void CommandList::setPipeline(PipelineHandle h) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (s.queue == Queue::Transfer)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.pipeline", "transfer lists cannot bind pipelines"});
    std::shared_lock guard(s.device->lock);
    PipelineObject* p = s.device->pipelines.get(h);
    if (!p)
        return s.fail(stale("commands.pipeline", "pipeline"));
    if (p->compute) {
        if (s.inPass)
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pipeline", "compute pipelines are bound outside a pass"});
    } else {
        if (!s.inPass)
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pipeline", "setPipeline outside a pass"});
        if (p->colors != s.passColors || p->depth != s.passDepth)
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pipeline", "pipeline target formats do not match the pass"});
    }
    if (!s.reference(Kind::Pipeline, h.index, h.generation, "commands.pipeline"))
        return;
    s.device->vk.vkCmdBindPipeline(s.cmd, p->compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS, p->pipeline);
    if (!p->compute)
        s.device->vk.vkCmdSetFrontFace(s.cmd, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    s.hasPipeline = true;
    s.computePipeline = p->compute;
    s.pipelineConstants = p->pushConstantBytes;
}

void CommandList::setVertexBuffer(std::uint32_t binding, BufferHandle h, std::uint64_t offset) {
    auto& s = *impl_;
    if (s.error)
        return;
    auto where = "commands.vertex" + std::to_string(binding);
    std::shared_lock guard(s.device->lock);
    BufferObject* b = s.device->buffers.get(h);
    if (!b)
        return s.fail(stale(where, "vertex buffer"));
    if (s.queue != Queue::Graphics || !(b->usage & Vertex) || offset >= b->size)
        return s.fail(Error{ErrorCode::InvalidValue, where, "buffer is not a vertex buffer, the offset is past its end, or the list is not a graphics list"});
    if (!s.reference(Kind::Buffer, h.index, h.generation, where.c_str()))
        return;
    VkDeviceSize o = offset;
    s.device->vk.vkCmdBindVertexBuffers(s.cmd, binding, 1, &b->buffer, &o);
}

void CommandList::setIndexBuffer(BufferHandle h, std::uint64_t offset, bool wide) {
    auto& s = *impl_;
    if (s.error)
        return;
    std::shared_lock guard(s.device->lock);
    BufferObject* b = s.device->buffers.get(h);
    if (!b)
        return s.fail(stale("commands.index", "index buffer"));
    if (s.queue != Queue::Graphics || !(b->usage & Index) || offset >= b->size)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.index", "buffer is not an index buffer, the offset is past its end, or the list is not a graphics list"});
    if (!s.reference(Kind::Buffer, h.index, h.generation, "commands.index"))
        return;
    s.device->vk.vkCmdBindIndexBuffer(s.cmd, b->buffer, offset, wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
}

void CommandList::pushConstants(std::span<const std::byte> bytes, std::uint32_t offset) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.hasPipeline)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.constants", "pushConstants before setPipeline"});
    if (offset % 4 || bytes.size() % 4 || offset + bytes.size() > s.pipelineConstants)
        return s.fail(Error{ErrorCode::OutOfRange, "commands.constants",
                            "push constants [" + std::to_string(offset) + ", " + std::to_string(offset + bytes.size()) +
                                ") exceed the pipeline's " + std::to_string(s.pipelineConstants) + " bytes or are not 4-byte aligned"});
    s.device->vk.vkCmdPushConstants(s.cmd, s.device->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT,
                                    offset, static_cast<std::uint32_t>(bytes.size()), bytes.data());
}

void CommandList::draw(std::uint32_t vertices, std::uint32_t instances, std::uint32_t firstVertex, std::uint32_t firstInstance) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.inPass || !s.hasPipeline || s.computePipeline)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.draw", "draw without a graphics pipeline inside a pass"});
    s.device->vk.vkCmdDraw(s.cmd, vertices, instances, firstVertex, firstInstance);
}

void CommandList::drawIndexed(std::uint32_t indices, std::uint32_t instances, std::uint32_t firstIndex, std::int32_t vertexOffset,
                              std::uint32_t firstInstance) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.inPass || !s.hasPipeline || s.computePipeline)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.draw", "drawIndexed without a graphics pipeline inside a pass"});
    s.device->vk.vkCmdDrawIndexed(s.cmd, indices, instances, firstIndex, vertexOffset, firstInstance);
}

void CommandList::setViewport(float x, float y, float width, float height, float minDepth, float maxDepth) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.viewport", "setViewport outside a pass"});
    if (!(width > 0) || !(height > 0) || !(minDepth >= 0 && minDepth <= 1) || !(maxDepth >= 0 && maxDepth <= 1))
        return s.fail(Error{ErrorCode::OutOfRange, "commands.viewport", "the viewport needs a positive size and depths in [0, 1]"});
    // Flipped like the pass viewport, so that +y is up in clip space.
    VkViewport viewport{x, y + height, width, -height, minDepth, maxDepth};
    s.device->vk.vkCmdSetViewport(s.cmd, 0, 1, &viewport);
}

void CommandList::setScissor(std::int32_t x, std::int32_t y, std::uint32_t width, std::uint32_t height) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.scissor", "setScissor outside a pass"});
    if (x < 0 || y < 0)
        return s.fail(Error{ErrorCode::OutOfRange, "commands.scissor", "the scissor rectangle starts at a negative position"});
    VkRect2D scissor{{x, y}, {width, height}};
    s.device->vk.vkCmdSetScissor(s.cmd, 0, 1, &scissor);
}

void CommandList::clearRect(std::optional<std::array<float, 4>> color, std::optional<float> depth, std::int32_t x, std::int32_t y,
                            std::uint32_t width, std::uint32_t height) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.clear", "clearRect outside a pass"});
    if (x < 0 || y < 0 || width == 0 || height == 0 || static_cast<std::uint64_t>(x) + width > s.passWidth ||
        static_cast<std::uint64_t>(y) + height > s.passHeight)
        return s.fail(Error{ErrorCode::OutOfRange, "commands.clear", "the rectangle is empty or leaves the pass targets"});
    if (depth && (!s.passHasDepth || !(*depth >= 0 && *depth <= 1)))
        return s.fail(Error{ErrorCode::InvalidValue, "commands.clear", "depth clear needs a depth target and a value in [0, 1]"});
    std::vector<VkClearAttachment> attachments;
    if (color)
        for (std::uint32_t i = 0; i < s.passColorCount; ++i) {
            VkClearAttachment a{VK_IMAGE_ASPECT_COLOR_BIT, i, {}};
            std::memcpy(a.clearValue.color.float32, color->data(), sizeof(float) * 4);
            attachments.push_back(a);
        }
    if (depth) {
        VkClearAttachment a{VK_IMAGE_ASPECT_DEPTH_BIT, 0, {}};
        a.clearValue.depthStencil.depth = *depth;
        attachments.push_back(a);
    }
    if (attachments.empty())
        return;
    VkClearRect rect{{{x, y}, {width, height}}, 0, 1};
    s.device->vk.vkCmdClearAttachments(s.cmd, static_cast<std::uint32_t>(attachments.size()), attachments.data(), 1, &rect);
}

void CommandList::setFrontFace(bool clockwise) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.inPass || !s.hasPipeline || s.computePipeline)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.frontFace", "setFrontFace needs a graphics pipeline inside a pass"});
    s.device->vk.vkCmdSetFrontFace(s.cmd, clockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE);
}

void CommandList::release(BufferHandle h) {
    auto& s = *impl_;
    if (s.error)
        return;
    std::shared_lock guard(s.device->lock);
    if (!s.device->buffers.get(h))
        return s.fail(stale("commands.release", "buffer"));
    if (std::any_of(s.owned.begin(), s.owned.end(), [&](BufferHandle o) { return o.index == h.index && o.generation == h.generation; }))
        return s.fail(Error{ErrorCode::InvalidValue, "commands.release", "the buffer is already released to this list"});
    s.owned.push_back(h);
}

namespace {
// Checks an indirect argument range and returns the Vulkan buffer, or latches an error.
VkBuffer indirectBuffer(CommandList::Impl& s, BufferHandle h, std::uint64_t offset, std::uint32_t count, std::uint32_t stride,
                        std::uint32_t record, const char* where) {
    if (!s.inPass || !s.hasPipeline || s.computePipeline) {
        s.fail(Error{ErrorCode::InvalidValue, where, "indirect draws need a graphics pipeline inside a pass"});
        return VK_NULL_HANDLE;
    }
    BufferObject* b = s.device->buffers.get(h);
    if (!b) {
        s.fail(stale(where, "indirect buffer"));
        return VK_NULL_HANDLE;
    }
    if (!(b->usage & Indirect)) {
        s.fail(Error{ErrorCode::InvalidValue, where, "buffer '" + b->label + "' lacks Indirect usage"});
        return VK_NULL_HANDLE;
    }
    if (offset % 4 || stride % 4 || stride < record) {
        s.fail(Error{ErrorCode::InvalidValue, where, "indirect offsets and strides must be 4-byte aligned and strides at least " + std::to_string(record)});
        return VK_NULL_HANDLE;
    }
    if (count > 1 && !s.device->multiDrawIndirect) {
        s.fail(Error{ErrorCode::GpuFeature, where, s.device->adapter.name + " lacks multiDrawIndirect"});
        return VK_NULL_HANDLE;
    }
    if (count > s.device->limits.maxDrawIndirectCount) {
        s.fail(Error{ErrorCode::OutOfRange, where, std::to_string(count) + " draws exceed the adapter's indirect draw limit"});
        return VK_NULL_HANDLE;
    }
    std::uint64_t end = count == 0 ? offset : offset + std::uint64_t{count - 1} * stride + record;
    if (end > b->size) {
        s.fail(Error{ErrorCode::OutOfRange, where,
                     std::to_string(count) + " records from " + std::to_string(offset) + " exceed buffer '" + b->label + "' (" + std::to_string(b->size) + " bytes)"});
        return VK_NULL_HANDLE;
    }
    if (!s.reference(Kind::Buffer, h.index, h.generation, where))
        return VK_NULL_HANDLE;
    return b->buffer;
}
}

void CommandList::drawIndirect(BufferHandle buffer, std::uint64_t offset, std::uint32_t count, std::uint32_t stride) {
    auto& s = *impl_;
    if (s.error)
        return;
    std::shared_lock guard(s.device->lock);
    if (VkBuffer b = indirectBuffer(s, buffer, offset, count, stride, 16, "commands.drawIndirect"))
        s.device->vk.vkCmdDrawIndirect(s.cmd, b, offset, count, stride);
}

void CommandList::drawIndexedIndirect(BufferHandle buffer, std::uint64_t offset, std::uint32_t count, std::uint32_t stride) {
    auto& s = *impl_;
    if (s.error)
        return;
    std::shared_lock guard(s.device->lock);
    if (VkBuffer b = indirectBuffer(s, buffer, offset, count, stride, 20, "commands.drawIndexedIndirect"))
        s.device->vk.vkCmdDrawIndexedIndirect(s.cmd, b, offset, count, stride);
}

void CommandList::drawIndexedIndirectCount(BufferHandle buffer, std::uint64_t offset, BufferHandle countBuffer, std::uint64_t countOffset,
                                           std::uint32_t maxCount, std::uint32_t stride) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.device->adapter.drawIndirectCount)
        return s.fail(Error{ErrorCode::GpuFeature, "commands.drawIndirectCount", s.device->adapter.name + " lacks drawIndirectCount"});
    std::shared_lock guard(s.device->lock);
    VkBuffer args = indirectBuffer(s, buffer, offset, maxCount, stride, 20, "commands.drawIndirectCount");
    if (!args)
        return;
    VkBuffer counts = indirectBuffer(s, countBuffer, countOffset, 1, 4, 4, "commands.drawIndirectCount");
    if (!counts)
        return;
    s.device->vk.vkCmdDrawIndexedIndirectCount(s.cmd, args, offset, counts, countOffset, maxCount, stride);
}

std::array<std::uint32_t, 3> Device::dispatchLimits() const noexcept {
    return std::to_array(impl_->limits.maxComputeWorkGroupCount);
}

std::optional<Error> detail::validateDispatch(std::array<std::uint32_t, 3> limits, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    if (x > limits[0] || y > limits[1] || z > limits[2])
        return Error{ErrorCode::OutOfRange, "commands.dispatch",
                     "dispatch " + std::to_string(x) + "x" + std::to_string(y) + "x" + std::to_string(z) + " exceeds the adapter's group count limit"};
    return std::nullopt;
}

void CommandList::dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (s.inPass || !s.hasPipeline || !s.computePipeline)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.dispatch", "dispatch needs a compute pipeline, outside a pass"});
    if (auto error = validateDispatch(std::to_array(s.device->limits.maxComputeWorkGroupCount), x, y, z))
        return s.fail(std::move(*error));
    s.device->vk.vkCmdDispatch(s.cmd, x, y, z);
}

void CommandList::copyBuffer(BufferHandle source, std::uint64_t sourceOffset, BufferHandle destination, std::uint64_t destinationOffset,
                             std::uint64_t bytes) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.copy", "copies are recorded outside a pass"});
    std::shared_lock guard(s.device->lock);
    BufferObject* src = s.device->buffers.get(source);
    BufferObject* dst = s.device->buffers.get(destination);
    if (!src || !dst)
        return s.fail(stale("commands.copy", src ? "destination buffer" : "source buffer"));
    if (!((src->usage & TransferSource) || src->memory == Memory::Upload))
        return s.fail(Error{ErrorCode::InvalidValue, "commands.copy", "source buffer '" + src->label + "' lacks TransferSource usage"});
    if (!((dst->usage & TransferDestination) || dst->memory != Memory::Upload))
        return s.fail(Error{ErrorCode::InvalidValue, "commands.copy", "destination buffer '" + dst->label + "' lacks TransferDestination usage"});
    if (bytes == 0 || sourceOffset > src->size || bytes > src->size - sourceOffset || destinationOffset > dst->size ||
        bytes > dst->size - destinationOffset)
        return s.fail(Error{ErrorCode::OutOfRange, "commands.copy",
                            "copy of " + std::to_string(bytes) + " bytes from " + std::to_string(sourceOffset) + " to " +
                                std::to_string(destinationOffset) + " is empty or exceeds a buffer"});
    if (source.index == destination.index && sourceOffset < destinationOffset + bytes && destinationOffset < sourceOffset + bytes)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.copy", "source and destination ranges overlap"});
    if (!s.reference(Kind::Buffer, source.index, source.generation, "commands.copy") ||
        !s.reference(Kind::Buffer, destination.index, destination.generation, "commands.copy"))
        return;
    VkBufferCopy region{sourceOffset, destinationOffset, bytes};
    s.device->vk.vkCmdCopyBuffer(s.cmd, src->buffer, dst->buffer, 1, &region);
}

namespace {
void copyBaseLevel(const VolkDeviceTable& vk, VkCommandBuffer cmd, const TextureObject& src, VkBuffer dst) {
    VkBufferImageCopy copy{};
    const VkImageAspectFlags aspect = isDepth(src.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource = {aspect, 0, 0, 1};
    copy.imageExtent = {src.width, src.height, 1};
    vk.vkCmdCopyImageToBuffer(cmd, src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, 1, &copy);

    // Make the transfer visible to mapped host reads after the timeline wait and invalidate.
    VkBufferMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = dst;
    barrier.size = std::uint64_t{src.width} * src.height * bytesPerPixel(src.format);
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.bufferMemoryBarrierCount = 1;
    dep.pBufferMemoryBarriers = &barrier;
    vk.vkCmdPipelineBarrier2(cmd, &dep);
}
}

void CommandList::copyTextureToBuffer(TextureHandle source, BufferHandle destination) {
    auto& s = *impl_;
    if (s.error)
        return;
    constexpr auto where = "commands.copyTextureToBuffer";
    if (s.queue != Queue::Graphics || s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, where, "texture copies need a graphics list outside a pass"});
    std::shared_lock guard(s.device->lock);
    auto* src = s.device->textures.get(source);
    auto* dst = s.device->buffers.get(destination);
    if (!src || !dst)
        return s.fail(stale(where, src ? "destination buffer" : "source texture"));
    if (!(src->usage & CopySource))
        return s.fail(Error{ErrorCode::InvalidValue, where, "source texture lacks CopySource usage"});
    if (src->format != Format::RGBA8Unorm && src->format != Format::RGBA8Srgb &&
        src->format != Format::R32Uint && src->format != Format::D32Float)
        return s.fail(Error{ErrorCode::Unsupported, where, std::string("cannot copy ") + formatName(src->format)});
    if (dst->memory != Memory::Readback || !(dst->usage & TransferDestination))
        return s.fail(Error{ErrorCode::InvalidValue, where, "destination must be a TransferDestination readback buffer"});
    if (dst->size < std::uint64_t{src->width} * src->height * 4)
        return s.fail(Error{ErrorCode::OutOfRange, where, "destination buffer is too small for the base level"});
    if (!s.reference(Kind::Texture, source.index, source.generation, where) ||
        !s.reference(Kind::Buffer, destination.index, destination.generation, where))
        return;
    s.transition(source, *src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    copyBaseLevel(s.device->vk, s.cmd, *src, dst->buffer);
}

void CommandList::use(TextureHandle h) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (s.queue != Queue::Graphics)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.use", "textures are used from graphics lists"});
    if (s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.use", "use() is recorded outside a pass"});
    std::shared_lock guard(s.device->lock);
    TextureObject* t = s.device->textures.get(h);
    if (!t)
        return s.fail(stale("commands.use", "texture"));
    if (!s.reference(Kind::Texture, h.index, h.generation, "commands.use"))
        return;
    if (t->usage & Sampled)
        s.transition(h, *t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    else if (t->usage & StorageImage)
        s.transition(h, *t, VK_IMAGE_LAYOUT_GENERAL);
}

void CommandList::useStorage(TextureHandle h) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (s.queue != Queue::Graphics)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.useStorage", "textures are used from graphics lists"});
    if (s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.useStorage", "useStorage() is recorded outside a pass"});
    std::shared_lock guard(s.device->lock);
    TextureObject* t = s.device->textures.get(h);
    if (!t)
        return s.fail(stale("commands.useStorage", "texture"));
    if (!(t->usage & StorageImage))
        return s.fail(Error{ErrorCode::InvalidValue, "commands.useStorage", "texture lacks StorageImage usage"});
    if (!s.reference(Kind::Texture, h.index, h.generation, "commands.useStorage"))
        return;
    s.transition(h, *t, VK_IMAGE_LAYOUT_GENERAL);
}

void CommandList::use(BufferHandle h) {
    auto& s = *impl_;
    if (s.error)
        return;
    std::shared_lock guard(s.device->lock);
    if (!s.device->buffers.get(h))
        return s.fail(stale("commands.use", "buffer"));
    s.reference(Kind::Buffer, h.index, h.generation, "commands.use");
}

void CommandList::use(SamplerHandle h) {
    auto& s = *impl_;
    if (s.error)
        return;
    std::shared_lock guard(s.device->lock);
    if (!s.device->samplers.get(h))
        return s.fail(stale("commands.use", "sampler"));
    s.reference(Kind::Sampler, h.index, h.generation, "commands.use");
}

void CommandList::timestamp(std::string_view name) {
    auto& s = *impl_;
    auto& d = *s.device;
    if (!d.stageTiming || s.error || !d.queues[s.slot].timestampBits)
        return;
    if (s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.timestamp", "timestamp inside a pass"});
    auto& pool = s.pool;
    if (pool.names.size() >= pool.maxMarkers)
        return s.fail(Error{ErrorCode::Exhausted, "commands.timestamp", "too many stage markers in this list"});
    if (!pool.markers) {
        VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        info.queryType = VK_QUERY_TYPE_TIMESTAMP;
        info.queryCount = pool.maxMarkers;
        if (auto r = d.vk.vkCreateQueryPool(d.device, &info, nullptr, &pool.markers); r != VK_SUCCESS)
            return s.fail(vkError("commands.timestamp", "vkCreateQueryPool", r));
    }
    if (pool.names.empty())
        d.vk.vkCmdResetQueryPool(s.cmd, pool.markers, 0, pool.maxMarkers);
    d.vk.vkCmdWriteTimestamp2(s.cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool.markers, std::uint32_t(pool.names.size()));
    pool.names.emplace_back(name);
}

void CommandList::barrier() {
    auto& s = *impl_;
    if (s.error)
        return;
    if (s.inPass)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.barrier", "barriers are recorded outside a pass"});
    memoryBarrier(s.device->vk, s.cmd);
}

void CommandList::waitFor(Ticket ticket) {
    auto& s = *impl_;
    if (s.error || ticket.value == 0)
        return;
    s.waits.push_back(ticket);
}

// ---------------------------------------------------------------------------------------------
Result<QueueValue> Device::Impl::submitLists(std::vector<std::unique_ptr<CommandList::Impl>>& lists, const SubmitExtras& extras) {
    for (auto& l : lists) {
        if (l->error)
            return *l->error;
        if (l->inPass)
            return Error{ErrorCode::InvalidValue, "commands.pass", "submitted with an open pass; call endPass"};
    }
    for (auto& l : lists)
        if (VkResult r = vk.vkEndCommandBuffer(l->cmd); r != VK_SUCCESS)
            return vkError("gpu.commands", "vkEndCommandBuffer", r);

    std::unique_lock guard(lock);
    collect();
    for (auto& l : lists)
        for (auto& [k, generation] : l->refs) {
            auto kind = static_cast<Kind>(k >> 32);
            if (!tracking(*this, kind, static_cast<std::uint32_t>(k), generation))
                return Error{ErrorCode::StaleHandle, "commands", std::string("the list uses a ") + kindText(kind) + " destroyed before submission"};
        }
    if (batch.open)
        if (auto flushed = flushBatch(); std::holds_alternative<Error>(flushed))
            return std::get<Error>(flushed);

    std::uint8_t slot = lists[0]->slot;
    auto& q = queues[slot];
    Timeline waits{};
    for (auto& l : lists) {
        for (auto& [k, generation] : l->refs) {
            Tracking* t = tracking(*this, static_cast<Kind>(k >> 32), static_cast<std::uint32_t>(k), generation);
            for (std::size_t i = 0; i < QueueSlots; ++i)
                if (i != slot)
                    waits[i] = std::max(waits[i], t->lastUse[i]);
            if (t->ready.value && t->ready.slot != slot)
                waits[t->ready.slot] = std::max(waits[t->ready.slot], t->ready.value);
        }
        for (Ticket w : l->waits) {
            QueueValue v = resolve(w);
            if (v.value > queues[v.slot].submitted)
                return Error{ErrorCode::InvalidValue, "commands.wait", "the list waits for a ticket that was never submitted"};
            if (v.slot != slot)
                waits[v.slot] = std::max(waits[v.slot], v.value);
        }
    }

    // One small glue buffer before each list resolves image layouts from the state left by
    // earlier submissions and orders the list after all earlier memory writes.
    CommandPool glue = takePool(q.family);
    if (!glue.pool)
        return Error{ErrorCode::GpuFailure, "gpu.submit", "vkCreateCommandPool failed"};
    std::unordered_map<std::uint32_t, VkImageLayout> current;
    std::vector<VkCommandBufferSubmitInfo> buffersToRun;
    bool stamp = timing && q.timestampBits > 0;
    std::uint32_t query = (nextQuery % timedSubmissions) * 2;
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    for (std::size_t k = 0; k < lists.size(); ++k) {
        VkCommandBuffer g = nextBuffer(glue);
        if (!g) {
            giveBack(std::move(glue));
            return Error{ErrorCode::GpuFailure, "gpu.submit", "vkAllocateCommandBuffers failed"};
        }
        vk.vkBeginCommandBuffer(g, &begin);
        if (stamp && k == 0) {
            vk.vkCmdResetQueryPool(g, queries, query, 2);
            vk.vkCmdWriteTimestamp2(g, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries, query);
        }
        memoryBarrier(vk, g);
        for (auto& use : lists[k]->textures) {
            TextureObject* t = textures.get(use.index, use.generation);
            auto it = current.find(use.index);
            VkImageLayout from = it != current.end() ? it->second : t->layout;
            if (from != use.first)
                imageBarrier(vk, g, t->image, isDepth(t->format), from, use.first, true);
            current[use.index] = use.last;
        }
        vk.vkEndCommandBuffer(g);
        buffersToRun.push_back({VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, g, 0});
        buffersToRun.push_back({VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, lists[k]->cmd, 0});
    }
    if (stamp) {
        VkCommandBuffer e = nextBuffer(glue);
        vk.vkBeginCommandBuffer(e, &begin);
        vk.vkCmdWriteTimestamp2(e, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries, query + 1);
        vk.vkEndCommandBuffer(e);
        buffersToRun.push_back({VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, e, 0});
    }

    std::vector<VkSemaphoreSubmitInfo> waitInfos = extras.waits;
    for (std::size_t i = 0; i < QueueSlots; ++i)
        if (waits[i] && i != slot)
            waitInfos.push_back({VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, queues[i].timeline, waits[i], VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0});
    std::vector<VkSemaphoreSubmitInfo> signalInfos = extras.signals;
    signalInfos.push_back({VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, q.timeline, q.submitted + 1, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0});
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.waitSemaphoreInfoCount = static_cast<std::uint32_t>(waitInfos.size());
    submit.pWaitSemaphoreInfos = waitInfos.data();
    submit.commandBufferInfoCount = static_cast<std::uint32_t>(buffersToRun.size());
    submit.pCommandBufferInfos = buffersToRun.data();
    submit.signalSemaphoreInfoCount = static_cast<std::uint32_t>(signalInfos.size());
    submit.pSignalSemaphoreInfos = signalInfos.data();
    if (VkResult r = vk.vkQueueSubmit2(q.queue, 1, &submit, VK_NULL_HANDLE); r != VK_SUCCESS) {
        giveBack(std::move(glue));
        return vkError("gpu.submit", "vkQueueSubmit2", r);
    }
    std::uint64_t value = ++q.submitted;
    std::uint32_t listIndex = 0;
    for (auto& l : lists) {
        l->pool.listIndex = listIndex++;
        for (auto& [k, generation] : l->refs)
            tracking(*this, static_cast<Kind>(k >> 32), static_cast<std::uint32_t>(k), generation)->lastUse[slot] = value;
        retired.push_back({{slot, value}, std::move(l->pool)});
        l->pool = {};
        l->submitted = true;
        if (l->submission)
            l->submission->store(SubmissionState::Submitted, std::memory_order_release);
        for (auto h : l->owned)
            if (buffers.get(h))
                releaseBuffer(h);
        l->owned.clear();
    }
    for (auto& [index, after] : current)
        textures.slots[index].value.layout = after;
    retired.push_back({{slot, value}, std::move(glue)});
    if (stamp) {
        std::erase_if(timed, [&](auto& entry) {
            if (entry.second != query) return false;
            stages.erase(entry.first);
            return true;
        });
        timed.emplace(std::uint64_t{slot} << 56 | value, query);
        ++nextQuery;
    }
    return QueueValue{slot, value};
}

Result<Ticket> Device::submit(CommandList&& list) { return submit(std::span<CommandList>(&list, 1)); }

Result<Ticket> Device::submit(std::span<CommandList> lists) {
    HANIYA_ZONE("gpu.submit");
    auto& d = *impl_;
    if (lists.empty())
        return Error{ErrorCode::InvalidValue, "commands", "no command lists to submit"};
    std::vector<std::unique_ptr<CommandList::Impl>> owned;
    std::optional<Error> problem;
    for (auto& list : lists) {
        auto impl = std::move(list.impl_);
        if (!impl)
            problem = problem.value_or(Error{ErrorCode::InvalidValue, "commands", "command list was already submitted"});
        else if (impl->device != &d)
            problem = problem.value_or(Error{ErrorCode::ForeignHandle, "commands", "command list belongs to another device"});
        else if (!owned.empty() && impl->slot != owned[0]->slot)
            problem = problem.value_or(Error{ErrorCode::InvalidValue, "commands", "lists submitted together must target the same queue"});
        if (impl)
            owned.push_back(std::move(impl));
    }
    if (problem)
        return *problem;
    auto submitted = d.submitLists(owned, {});
    if (auto* e = std::get_if<Error>(&submitted))
        return *e;
    return d.ticket(std::get<QueueValue>(submitted));
}

std::optional<Error> Device::wait(Ticket ticket, std::uint64_t timeout) {
    auto& d = *impl_;
    QueueValue v = d.resolve(ticket);
    if (v.value == 0)
        return std::nullopt;
    {
        std::unique_lock guard(d.lock);
        if (v.value > d.queues[v.slot].submitted) {
            bool pendingUpload = d.batch.open && v.slot == d.slotOf[static_cast<int>(Queue::Transfer)] && v.value == d.queues[v.slot].submitted + 1;
            if (!pendingUpload)
                return Error{ErrorCode::InvalidValue, "gpu.wait", "the ticket was never submitted"};
            if (auto flushed = d.flushBatch(); std::holds_alternative<Error>(flushed))
                return std::get<Error>(flushed);
        }
    }
    Timeline values{};
    values[v.slot] = v.value;
    if (auto e = d.waitFor(values, timeout))
        return e;
    std::unique_lock guard(d.lock);
    d.collect();
    return std::nullopt;
}

bool Device::done(Ticket ticket) const {
    QueueValue v = impl_->resolve(ticket);
    {
        std::shared_lock guard(impl_->lock);
        if (v.value > impl_->queues[v.slot].submitted)
            return false;
    }
    return impl_->reached(v);
}

std::optional<Error> Device::waitIdle() {
    auto& d = *impl_;
    Timeline values{};
    {
        std::unique_lock guard(d.lock);
        if (d.batch.open)
            if (auto flushed = d.flushBatch(); std::holds_alternative<Error>(flushed))
                return std::get<Error>(flushed);
        for (std::size_t i = 0; i < QueueSlots; ++i)
            values[i] = d.queues[i].submitted;
    }
    if (auto e = d.waitFor(values))
        return e;
    std::unique_lock guard(d.lock);
    d.collect();
    return std::nullopt;
}

// ---------------------------------------------------------------------------------------------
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
    if (layer >= t.layers)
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
    std::uint64_t row = std::uint64_t{width} * bytesPerPixel(t.format);
    if (pixels.size() != row * height)
        return Error{ErrorCode::OutOfRange, where,
                     "mip " + std::to_string(mip) + " is " + std::to_string(width) + "x" + std::to_string(height) + " (" + std::to_string(row * height) +
                         " bytes), got " + std::to_string(pixels.size())};
    if (row > ring.size)
        return Error{ErrorCode::OutOfRange, where, "a row is larger than the upload ring"};
    std::uint8_t slot = slotOf[static_cast<int>(Queue::Transfer)];
    // A patch is atomic. Reserve up to half the ring for it, keeping the default
    // 8 MiB patch capacity even on the smaller ring. Full mips still stream in quarters.
    const auto rowsPerPiece = w ? height : static_cast<std::uint32_t>(std::max<std::uint64_t>(1, (ring.size / 4) / row));
    VkCommandBuffer transitioned = VK_NULL_HANDLE;
    for (std::uint32_t y = 0; y < height;) {
        std::uint32_t rows = std::min(rowsPerPiece, height - y);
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
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, layer, 1};
        region.imageOffset = {static_cast<std::int32_t>(x0), static_cast<std::int32_t>(y0 + y), 0};
        region.imageExtent = {width, rows, 1};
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

// ---------------------------------------------------------------------------------------------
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
        if (isDepth(t->format) || t->layers != 1)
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
            copyBaseLevel(d.vk, s.cmd, *t, buffer);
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
