// What a device reports about itself: memory heaps, live objects and GPU times.
#include "Internal.hpp"

#include <algorithm>

namespace haniya::gpu {
using namespace detail;

std::vector<MemoryHeap> Device::memory() const {
    auto& d = *impl_;
    VkPhysicalDeviceMemoryProperties props;
    d.instance->vki.vkGetPhysicalDeviceMemoryProperties(d.physical, &props);
    std::vector<VmaBudget> budgets(props.memoryHeapCount);
    vmaGetHeapBudgets(d.allocator, budgets.data());
    std::vector<MemoryHeap> heaps;
    for (std::uint32_t i = 0; i < props.memoryHeapCount; ++i) {
        MemoryHeap h;
        h.size = props.memoryHeaps[i].size;
        h.budget = budgets[i].budget;
        h.usage = budgets[i].usage;
        h.allocated = budgets[i].statistics.allocationBytes;
        h.deviceLocal = props.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
        heaps.push_back(h);
    }
    return heaps;
}

DeviceStats Device::stats() const {
    auto& d = *impl_;
    std::shared_lock guard(d.lock);
    DeviceStats s;
    s.buffers = d.buffers.count;
    s.textures = d.textures.count;
    s.pipelines = d.pipelines.count;
    s.samplers = d.samplers.count;
    s.pendingReleases = static_cast<std::uint32_t>(d.garbage.size());
    s.ringSize = d.ring.size;
    for (auto& r : d.ring.regions)
        s.ringUsed += r.end - r.begin;
    s.uploadedBytes = d.uploadedBytes;
    s.pipelineCacheLoaded = d.cacheLoaded;
    return s;
}

Result<std::vector<StageTime>> Device::stageTimes(Ticket t) {
    auto& d = *impl_;
    if (!d.stageTiming)
        return Error{ErrorCode::InvalidValue, "gpu.stages", "enable DeviceOptions::stageTiming first"};
    if (auto error = wait(t)) return *error;
    const auto v = d.resolve(t);
    std::shared_lock guard(d.lock);
    auto it = d.stages.find(std::uint64_t{v.slot} << 56 | v.value);
    if (it == d.stages.end())
        return Error{ErrorCode::InvalidValue, "gpu.stages", "no stage intervals or expired ticket"};
    auto result = it->second;
    if (auto* stages = std::get_if<std::vector<StageTime>>(&result))
        std::stable_sort(stages->begin(), stages->end(), [](const auto& a, const auto& b) { return a.list < b.list; });
    return result;
}

Result<double> Device::gpuTime(Ticket t) {
    auto& d = *impl_;
    if (!d.timing)
        return Error{ErrorCode::InvalidValue, "gpu.timing", "the device was created without DeviceOptions::timing"};
    QueueValue v = d.resolve(t);
    std::uint32_t first;
    {
        std::shared_lock guard(d.lock);
        auto it = d.timed.find(std::uint64_t{v.slot} << 56 | v.value);
        if (it == d.timed.end())
            return Error{ErrorCode::InvalidValue, "gpu.timing", "no timestamps for this ticket (too old, or a transfer submission)"};
        first = it->second;
    }
    if (auto e = wait(t))
        return *e;
    std::uint64_t stamps[2]{};
    if (VkResult r = d.vk.vkGetQueryPoolResults(d.device, d.queries, first, 2, sizeof stamps, stamps, sizeof(std::uint64_t),
                                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
        r != VK_SUCCESS)
        return vkError("gpu.timing", "vkGetQueryPoolResults", r);
    std::uint32_t bits = d.queues[v.slot].timestampBits;
    std::uint64_t mask = bits >= 64 ? ~0ull : (1ull << bits) - 1;
    std::uint64_t ticks = (stamps[1] - stamps[0]) & mask;
    return static_cast<double>(ticks) * d.limits.timestampPeriod / 1.0e6;
}
}
