// Submission with automatic barriers between lists, and waiting on timelines.
#include "Internal.hpp"
#include "Profile.hpp"

#include <algorithm>
#include <utility>

namespace haniya::gpu {
using namespace detail;

namespace {
Tracking* tracking(Device::Impl& d, Kind kind, std::uint32_t index, std::uint32_t generation) {
    switch (kind) {
    case Kind::Buffer: return d.buffers.get(index, generation);
    case Kind::Texture: return d.textures.get(index, generation);
    case Kind::Pipeline: return d.pipelines.get(index, generation);
    case Kind::Sampler: return d.samplers.get(index, generation);
    }
    return nullptr;
}
}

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
                imageBarrier(vk, g, t->image, aspectsOf(t->format), from, use.first, true);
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
        for (auto& run : std::exchange(l->after, {})) {
            Tracking used;
            used.lastUse[slot] = value;
            defer(used, std::move(run));
        }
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
    d.collect(true);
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
    d.collect(true);
    return std::nullopt;
}
}
