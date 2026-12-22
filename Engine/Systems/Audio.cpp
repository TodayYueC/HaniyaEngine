#include <haniya/systems/Audio.hpp>
#include <cmath>

namespace haniya::systems {
namespace {
template<class T> auto keyOf(const T& r) {
    return std::tuple{r.cue, r.source.world, r.source.slot, r.source.generation, r.rate, r.bus, r.priority, r.fadeIn, r.startAt};
}
}  // namespace

Status installAudio(Simulation& simulation) { return simulation.registerStream<AudioRequest>("core.Audio"); }

std::vector<AudioCue> AudioQueue::collect(Tick tick, std::span<const AudioRequest> requests) {
    std::vector<AudioCue> result;
    std::map<Key, std::size_t> index;
    for (const auto& request : requests) {
        if (request.cue.empty() || !std::isfinite(request.gain) || request.gain < 0 || !std::isfinite(request.pan) ||
            std::abs(request.pan) > 1 || !std::isfinite(request.rate) || request.rate <= 0) {
            ++rejected_;
            continue;
        }
        const Key key = keyOf(request);
        if (auto it = index.find(key); it != index.end() && !request.loop) {
            auto& kept = result[it->second];
            if (request.gain > kept.gain) {
                kept.gain = request.gain;
                kept.pan = request.pan;
            }
            if (request.id) kept.ids.push_back(request.id);
            ++merged_;
            continue;
        }
        if (auto it = last_.find(key); it != last_.end() && retrigger_ && tick.value - it->second.value < retrigger_) {
            ++suppressed_;
            continue;
        }
        if (!request.loop) index.emplace(key, result.size());
        result.push_back({tick, request.cue, request.source, request.gain, request.pan, {}, request.rate, request.loop, request.bus,
                          request.priority, request.fadeIn, request.startAt});
        if (request.id) result.back().ids.push_back(request.id);
    }
    if (retrigger_)
        for (const auto& cue : result) last_[keyOf(cue)] = tick;
    return result;
}
}
