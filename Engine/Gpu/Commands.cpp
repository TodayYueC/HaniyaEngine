// Command recording for haniya_gpu's Vulkan back end.
#include "Internal.hpp"
#include "Dispatch.hpp"

#include <algorithm>
#include <cstring>

namespace haniya::gpu {
using namespace detail;


namespace {
bool writable(VkImageLayout l) {
    return l == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL || l == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL || l == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL || l == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL || l == VK_IMAGE_LAYOUT_GENERAL;
}

std::uint64_t key(Kind kind, std::uint32_t index) { return std::uint64_t{static_cast<std::uint8_t>(kind)} << 32 | index; }
}

bool CommandList::Impl::reference(Kind kind, std::uint32_t index, std::uint32_t generation, const char* where) {
    auto [it, inserted] = refs.try_emplace(key(kind, index), generation);
    if (!inserted && it->second != generation) {
        std::string now;
        if (kind == Kind::Buffer)
            if (const auto* b = device->buffers.get(BufferHandle{index, generation})) now = " (now \"" + b->label + "\")";
        fail(Error{ErrorCode::StaleHandle, where, std::string("a destroyed ") + kindText(kind) + " and its replacement" + now + " are both used"});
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
    imageBarrier(device->vk, cmd, t.image, aspectsOf(t.format), use.last, to, false);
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
    for (auto& run : after)
        run();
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
    std::vector<VkImageView> views;
    for (std::size_t i = 0; i < pass.colors.size(); ++i) {
        const auto kept = pass.colors[i].resolve ? pass.colors[i].resolve : pass.colors[i].texture;
        auto view = s.device->targetView(kept, pass.colors[i].mip, pass.colors[i].layer, "commands.pass.color" + std::to_string(i));
        if (auto* e = std::get_if<Error>(&view)) return s.fail(*e);
        views.push_back(std::get<VkImageView>(view));
    }
    std::shared_lock guard(s.device->lock);
    std::vector<VkRenderingAttachmentInfo> colors;
    s.passColors.clear();
    s.passDepth.reset();
    std::uint32_t width = 0, height = 0;
    s.passSamples = 1;
    auto size = [&](const TextureObject& t, std::uint32_t mip = 0) -> bool {
        const auto w = std::max(1u, t.width >> mip), h = std::max(1u, t.height >> mip);
        if (width == 0) {
            width = w;
            height = h;
            s.passSamples = t.samples;
            return true;
        }
        return w == width && h == height && t.samples == s.passSamples;
    };
    // Moves the single-sampled target of a resolve into place and returns its view.
    auto resolveView = [&](TextureHandle h, const TextureObject& from, TextureUsage usage, VkImageLayout layout, const std::string& where, std::uint32_t mip = 0) -> VkImageView {
        TextureObject* t = s.device->textures.get(h);
        if (!t) {
            s.fail(stale(where, "resolve target"));
            return VK_NULL_HANDLE;
        }
        if (from.samples == 1 || t->samples != 1 || t->format != from.format || !(t->usage & usage) || std::max(1u, t->width >> mip) != from.width || std::max(1u, t->height >> mip) != from.height) {
            s.fail(Error{ErrorCode::InvalidValue, where, "a resolve needs a multisampled source and a single-sampled target of the same size and format"});
            return VK_NULL_HANDLE;
        }
        if (!s.reference(Kind::Texture, h.index, h.generation, "commands.pass"))
            return VK_NULL_HANDLE;
        s.transition(h, *t, layout);
        return t->view;
    };
    for (std::size_t i = 0; i < pass.colors.size(); ++i) {
        auto& target = pass.colors[i];
        auto where = "commands.pass.color" + std::to_string(i);
        TextureObject* t = s.device->textures.get(target.texture);
        if (!t)
            return s.fail(stale(where, "colour target"));
        if (!(t->usage & RenderTarget))
            return s.fail(Error{ErrorCode::InvalidValue, where, "texture is not a render target"});
        if (!size(*t, target.resolve ? 0 : target.mip))
            return s.fail(Error{ErrorCode::InvalidValue, where, "targets differ in size or sample count"});
        if (!s.reference(Kind::Texture, target.texture.index, target.texture.generation, "commands.pass"))
            return;
        s.transition(target.texture, *t, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = target.resolve ? t->view : views[i];
        a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        a.loadOp = target.clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (target.clear)
            std::memcpy(a.clearValue.color.float32, target.clear->data(), sizeof(float) * 4);
        if (target.resolve) {
            if (!resolveView(target.resolve, *t, RenderTarget, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, where + ".resolve", target.mip))
                return;
            a.resolveImageView = views[i];
            a.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            a.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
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
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pass.depth", "targets differ in size or sample count"});
        if (!s.reference(Kind::Texture, pass.depth->texture.index, pass.depth->texture.generation, "commands.pass"))
            return;
        const auto layout = hasStencil(t->format) ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        s.transition(pass.depth->texture, *t, layout);
        depth.imageView = t->view;
        depth.imageLayout = layout;
        depth.loadOp = pass.depth->clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil.depth = pass.depth->clear.value_or(1.0f);
        if (pass.depth->resolve) {
            depth.resolveImageView = resolveView(pass.depth->resolve, *t, DepthTarget, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, "commands.pass.depth.resolve");
            if (!depth.resolveImageView)
                return;
            depth.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
            depth.resolveImageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
        }
        s.passDepth = t->format;
    }
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = {{0, 0}, {width, height}};
    info.layerCount = 1;
    info.colorAttachmentCount = static_cast<std::uint32_t>(colors.size());
    info.pColorAttachments = colors.data();
    info.pDepthAttachment = pass.depth ? &depth : nullptr;
    info.pStencilAttachment = pass.depth && hasStencil(*s.passDepth) ? &depth : nullptr;  // Cleared, kept and resolved alike.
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
        if (p->samples != s.passSamples)
            return s.fail(Error{ErrorCode::InvalidValue, "commands.pipeline", "the pipeline draws " + std::to_string(p->samples) +
                                                                                  " samples into a pass of " + std::to_string(s.passSamples)});
    }
    if (!s.reference(Kind::Pipeline, h.index, h.generation, "commands.pipeline"))
        return;
    s.device->vk.vkCmdBindPipeline(s.cmd, p->compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS, p->pipeline);
    if (!p->compute)
        s.device->vk.vkCmdSetFrontFace(s.cmd, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    if (p->lines) s.device->vk.vkCmdSetLineWidth(s.cmd, 1.0f);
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
        VkClearAttachment a{aspectsOf(*s.passDepth), 0, {}};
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

void CommandList::setLineWidth(float pixels) {
    auto& s = *impl_;
    if (s.error)
        return;
    if (!s.inPass || !s.hasPipeline || s.computePipeline)
        return s.fail(Error{ErrorCode::InvalidValue, "commands.lineWidth", "setLineWidth needs a graphics pipeline inside a pass"});
    s.device->vk.vkCmdSetLineWidth(s.cmd, pixels);
}

void CommandList::release(BufferHandle h) {
    auto& s = *impl_;  // Also after an error: the buffer goes with the list.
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
    if (dst->memory == Memory::Readback) copiedForHost(s.device->vk, s.cmd, dst->buffer);
}

void CommandList::copyTextureToBuffer(TextureHandle source, BufferHandle destination, const TextureRegion& region) {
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
    auto part = region;
    const auto width = std::max(1u, src->width >> std::min(part.mip, 31u)), height = std::max(1u, src->height >> std::min(part.mip, 31u));
    const auto layers = src->dimension == TextureDimension::Tex3D ? std::max(1u, src->layers >> std::min(part.mip, 31u)) : src->layers;
    if (part.mip >= src->mips || part.layer >= layers || part.x >= width || part.y >= height || part.width > width - part.x || part.height > height - part.y)
        return s.fail(Error{ErrorCode::OutOfRange, where, "the region lies outside the texture"});
    if (!part.width) part.width = width - part.x;
    if (!part.height) part.height = height - part.y;
    if (dst->memory != Memory::Readback || !(dst->usage & TransferDestination))
        return s.fail(Error{ErrorCode::InvalidValue, where, "destination must be a TransferDestination readback buffer"});
    if (dst->size < std::uint64_t{part.width} * part.height * (isDepth(src->format) ? 4 : bytesPerPixel(src->format)))
        return s.fail(Error{ErrorCode::OutOfRange, where, "destination buffer is too small for the region"});
    if (!s.reference(Kind::Texture, source.index, source.generation, where) ||
        !s.reference(Kind::Buffer, destination.index, destination.generation, where))
        return;
    s.transition(source, *src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    copyRegion(s.device->vk, s.cmd, *src, dst->buffer, part);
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
    const auto block = pool.names.size() / pool.markerBlock;
    const auto index = std::uint32_t(pool.names.size() % pool.markerBlock);
    if (block == pool.markers.size()) {
        VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        info.queryType = VK_QUERY_TYPE_TIMESTAMP;
        info.queryCount = pool.markerBlock;
        VkQueryPool created = VK_NULL_HANDLE;
        if (auto r = d.vk.vkCreateQueryPool(d.device, &info, nullptr, &created); r != VK_SUCCESS)
            return s.fail(vkError("commands.timestamp", "vkCreateQueryPool", r));
        pool.markers.push_back(created);
    }
    if (index == 0) d.vk.vkCmdResetQueryPool(s.cmd, pool.markers[block], 0, pool.markerBlock);
    d.vk.vkCmdWriteTimestamp2(s.cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool.markers[block], index);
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
}
