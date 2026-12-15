#include <haniya/systems/Audio.hpp>
#include <cmath>

namespace haniya::systems {
Status installAudio(Simulation& simulation) { return simulation.registerStream<AudioRequest>("core.Audio"); }

std::vector<AudioCue> AudioQueue::collect(Tick tick, std::span<const AudioRequest> requests) {
    std::vector<AudioCue> result;
    std::map<Key, std::size_t> index;
    for (const auto& request : requests) {
        if (request.cue.empty() || !std::isfinite(request.gain) || request.gain < 0 || !std::isfinite(request.pan) ||
            std::abs(request.pan) > 1) {
            ++rejected_;
            continue;
        }
        const Key key{request.cue, request.source.world, request.source.slot, request.source.generation};
        if (auto it = index.find(key); it != index.end()) {
            auto& kept = result[it->second];
            if (request.gain > kept.gain) {
                kept.gain = request.gain;
                kept.pan = request.pan;
            }
            ++merged_;
            continue;
        }
        if (auto it = last_.find(key); it != last_.end() && retrigger_ && tick.value - it->second.value < retrigger_) {
            ++suppressed_;
            continue;
        }
        index.emplace(key, result.size());
        result.push_back({tick, request.cue, request.source, request.gain, request.pan});
    }
    for (const auto& cue : result)
        last_[Key{cue.cue, cue.source.world, cue.source.slot, cue.source.generation}] = tick;
    return result;
}
}
