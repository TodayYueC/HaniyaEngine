#include "GpuLoader.hpp"
#include <haniya/content/Parallel.hpp>
#include <algorithm>
#include <chrono>

namespace haniya {
template<class Data> void GpuLoader::bring(const std::shared_ptr<const Data>& data) {
    auto loaded = objects_.load(*data);
    if (std::holds_alternative<base::Error>(loaded)) return;
    const std::lock_guard held(lock_);
    arrived_.emplace_back(data, std::get<0>(std::move(loaded)));
}

void GpuLoader::bring(const render::Resources& resources, const gpu::Device& device, script::Opening& progress) {
    const auto once = [](auto list) {  // Equal ones share their content.
        std::ranges::sort(list);
        list.erase(std::ranges::unique(list).begin(), list.end());
        return list;
    };
    const auto textures = once(resources.textures());
    const auto meshes = once(resources.meshes());
    progress.all = textures.size() + meshes.size();
    const auto room = [&] {
        std::uint64_t most = 0;
        for (const auto& heap : device.memory())
            if (heap.deviceLocal) most = std::max(most, heap.budget - std::min(heap.budget, heap.usage));
        return most > (std::uint64_t(256) << 20);
    };
    content::inParallel(progress.all, [&](std::size_t i) {
        if (!progress.stop && room()) i < textures.size() ? bring(textures[i]) : bring(meshes[i - textures.size()]);
        ++progress.there;
    });
}

void GpuLoader::load(const script::Arriving& what, const std::function<bool()>& stopped) {
    if (std::this_thread::get_id() == owner_) return;
    for (const auto& texture : what.textures) if (!stopped()) bring(texture);
    for (const auto& mesh : what.meshes) if (!stopped()) bring(mesh);
    if (what.materials.empty()) return;
    std::unique_lock held(lock_);
    const auto request = std::make_shared<Request>(&what);
    requests_.push_back(request);
    // Nobody tells when the game gives an asset up.
    while (!request->done && !stopped()) changed_.wait_for(held, std::chrono::milliseconds(5));
    std::erase(requests_, request);
}

void GpuLoader::pump() {
    const std::lock_guard held(lock_);
    for (auto& [source, loaded] : std::exchange(arrived_, {}))
        if (auto object = objects_.take(*loaded); auto* id = std::get_if<std::uint64_t>(&object)) cache_.hold(source, *id);
    for (const auto& request : requests_) {
        if (!request->ready) {
            std::vector<const render::MaterialData*> materials;
            for (const auto& each : request->what->materials) materials.push_back(&each);
            request->ready = renderer_.expect(materials);
        }
        request->done = request->ready();
    }
    changed_.notify_all();
}
}  // namespace haniya
