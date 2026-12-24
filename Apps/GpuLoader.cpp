#include "GpuLoader.hpp"
#include <chrono>

namespace haniya {
void GpuLoader::load(const script::Arriving& what, const std::function<bool()>& stopped) {
    if (std::this_thread::get_id() == owner_) return;
    const auto bring = [&](const auto& list) {
        for (const auto& data : list) {
            if (stopped()) return;
            auto loaded = objects_.load(*data);
            if (std::holds_alternative<base::Error>(loaded)) continue;
            const std::lock_guard held(lock_);
            arrived_.emplace_back(data, std::get<0>(std::move(loaded)));
        }
    };
    bring(what.textures);
    bring(what.meshes);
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
