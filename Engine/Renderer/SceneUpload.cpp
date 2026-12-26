// The resident scene: one instance slot per drawn item, updated by copies recorded in the frame's list.
#include "Smoothing.hpp"
#include "ViewMath.hpp"

#include <haniya/base/Parallel.hpp>

#include <algorithm>
#include <cstring>
#include <map>
#include <utility>

namespace haniya::renderer {
using render::DrawItem;
using render::Frame;
using namespace detail;

namespace {
Renderer::Impl::SlotKey slotKey(const DrawItem& item) {
    return {item.entity.world, item.entity.slot, item.entity.generation, item.part, item.first, item.count};
}
}

void Renderer::Impl::reconcileSlots(const Frame& frame) {
    if (layout.size() == frame.items.size() && std::equal(layout.begin(), layout.end(), frame.items.begin(),
        [](const SlotKey& key, const DrawItem& item) { return key == slotKey(item); })) return;
    // Only membership and order edits require an index. Reclaim removed slots
    // before assigning new ones so a full replacement need not grow the buffer.
    ++slotLayout;
    std::map<SlotKey, std::uint32_t> old;
    for (std::size_t i = 0; i < layout.size(); ++i) old.emplace(layout[i], orderedSlots[i]);
    layout.resize(frame.items.size());
    orderedSlots.assign(layout.size(), UINT32_MAX);
    for (std::size_t i = 0; i < layout.size(); ++i) {
        layout[i] = slotKey(frame.items[i]);
        if (auto it = old.find(layout[i]); it != old.end()) {
            orderedSlots[i] = it->second;
            old.erase(it);
        }
    }
    for (const auto& entry : old) freeSlots.push_back(entry.second);
    for (auto& slot : orderedSlots) {
        if (slot != UINT32_MAX) continue;
        if (freeSlots.empty()) slot = slotCount++;
        else {
            slot = freeSlots.back();
            freeSlots.pop_back();
        }
        newSlots.push_back(slot);
    }
}

Result<std::span<const std::uint32_t>> Renderer::Impl::updateScene(const Frame& frame, gpu::CommandList& list, Stats& stats) {
    if (pendingScene) {
        const auto state = pendingScene->load(std::memory_order_acquire);
        if (state == gpu::SubmissionState::Submitted) {
            pendingScene.reset();
        } else if (state == gpu::SubmissionState::Abandoned || pendingScene != list.submissionState()) {
            // A different open list can still be discarded. Make this one
            // independently correct instead of assuming the earlier copies ran.
            onGpu.clear();
            residentSnapshot = 0;
            pendingScene.reset();
        }
    }
    const bool stay = std::exchange(residentPlaced, placed) == placed;  // The meshes are where they were.
    const bool same = stay && residentSnapshot && residentSnapshot == frame.snapshot;
    const bool delta = stay && residentSnapshot && residentSnapshot == frame.changesFrom;
    residentSnapshot = 0; // After a failed upload retry from the complete snapshot.
    newSlots.clear();
    if (delta) {
        for (const auto& [first, from] : frame.reordered) {
            ++slotLayout;
            const std::vector<SlotKey> keys(layout.begin() + first, layout.begin() + first + from.size());
            const std::vector<std::uint32_t> slots(orderedSlots.begin() + first, orderedSlots.begin() + first + from.size());
            for (std::size_t i = 0; i < from.size(); ++i) layout[first + i] = keys[from[i] - first], orderedSlots[first + i] = slots[from[i] - first];
        }
    } else if (!same) reconcileSlots(frame);
    next.resize(slotCount);

    if (!scene || slotCount > sceneCapacity) {
        const std::uint32_t capacity = std::max({64u, slotCount, sceneCapacity * 2});
        HANIYA_TRY(grown, device->createBuffer({std::uint64_t{capacity} * sizeof(Instance), gpu::Storage | gpu::TransferDestination,
                                               gpu::Memory::Device, "scene instances"}));
        if (scene)
            list.release(scene);  // earlier lists, submitted first, still read it
        scene = grown;
        sceneSlot = std::get<std::uint32_t>(device->bindless(scene));
        sceneCapacity = capacity;
        onGpu.clear();  // everything is copied again
    }
    list.use(scene);

    // Changed slots, merged into runs across small gaps, staged in one host-visible buffer.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> runs;  // [first, end)
    changedSlots.clear();
    const auto update = [&](std::size_t i, std::vector<std::uint32_t>& changed) {
        const auto s = orderedSlots[i];
        next[s] = instanceOf(frame.items[i]);
        const auto& mesh = places[frame.items[i].meshIndex];
        next[s].vertices = mesh.slot;
        next[s].vertexBase = mesh.base;
        next[s].pose = frame.items[i].pose ? poseAt[frame.items[i].pose - 1] : 0;
        if (s >= onGpu.size() || std::memcmp(&onGpu[s], &next[s], sizeof(Instance)) != 0)
            changed.push_back(s);
    };
    // Every item has a slot of its own.
    constexpr std::size_t share = 2048;
    const auto count = delta ? frame.changedItems.size() : same ? 0 : frame.items.size();
    std::vector<std::vector<std::uint32_t>> parts((count + share - 1) / share);
    base::parallel(parts.size(), [&](std::size_t part) {
        for (auto i = part * share; i < std::min(count, (part + 1) * share); ++i) update(delta ? frame.changedItems[i] : i, parts[part]);
    });
    for (const auto& part : parts) changedSlots.insert(changedSlots.end(), part.begin(), part.end());
    stats.rebuiltInstances += count;
    if (!std::is_sorted(changedSlots.begin(), changedSlots.end()))
        std::sort(changedSlots.begin(), changedSlots.end());
    for (auto s : changedSlots) {
        if (!runs.empty() && s - runs.back().second <= 8)
            runs.back().second = s + 1;
        else
            runs.push_back({s, s + 1});
    }
    stats.uploadedInstances = changedSlots.size();
    slotTurns.resize(slotCount);
    ++turn;
    for (const auto s : changedSlots) slotTurns[s] = turn;
    if (smoothing && !smoothing->views.empty()) {
        smoothing->changed.insert(smoothing->changed.end(), changedSlots.begin(), changedSlots.end());
        smoothing->fresh.insert(smoothing->fresh.end(), newSlots.begin(), newSlots.end());
    }
    if (runs.empty()) {
        residentSnapshot = frame.snapshot;
        return std::span<const std::uint32_t>(orderedSlots);
    }
    std::vector<Instance> gathered;
    if (runs.size() > 1)
        for (auto [first, last] : runs)
            gathered.insert(gathered.end(), next.begin() + first, next.begin() + last);
    const auto staged = runs.size() > 1 ? std::span<const Instance>(gathered) : std::span<const Instance>(next).subspan(runs[0].first, runs[0].second - runs[0].first);
    HANIYA_TRY(staging, device->createBuffer({staged.size_bytes(), gpu::TransferSource, gpu::Memory::Upload, "scene changes"}, std::as_bytes(staged)));
    std::uint64_t offset = 0;
    for (auto [first, last] : runs) {
        const std::uint64_t bytes = std::uint64_t{last - first} * sizeof(Instance);
        list.copyBuffer(staging, offset, scene, std::uint64_t{first} * sizeof(Instance), bytes);
        offset += bytes;
    }
    list.release(staging);
    list.barrier();
    pendingScene = list.submissionState();
    onGpu.resize(slotCount);
    for (auto [first, last] : runs)
        std::copy(next.begin() + first, next.begin() + last, onGpu.begin() + first);
    residentSnapshot = frame.snapshot;
    return std::span<const std::uint32_t>(orderedSlots);
}

}  // namespace haniya::renderer
