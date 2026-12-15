#pragma once
#include <haniya/world/Simulation.hpp>
#include <map>
#include <tuple>

namespace haniya::systems {
using namespace haniya::world;

// Written by game systems into the stream core.Audio. cue is a project alias resolved by the mixer.
struct AudioRequest {
    std::string cue;
    EntityHandle source{};
    float gain = 1;
    float pan = 0;
};

struct AudioCue {
    Tick tick;
    std::string cue;
    EntityHandle source;
    float gain;
    float pan;
    bool operator==(const AudioCue&) const = default;
};

Status installAudio(Simulation& simulation);

// Host-side filter between the simulation and a mixer. One cue per source and tick keeps the
// loudest request. retriggerTicks suppresses repeats of the same cue and source.
class AudioQueue {
public:
    explicit AudioQueue(std::uint32_t retriggerTicks = 0) : retrigger_(retriggerTicks) {}
    std::vector<AudioCue> collect(Tick tick, std::span<const AudioRequest> requests);
    std::size_t merged() const noexcept { return merged_; }
    std::size_t suppressed() const noexcept { return suppressed_; }
    std::size_t rejected() const noexcept { return rejected_; }

private:
    using Key = std::tuple<std::string, std::uint64_t, std::uint32_t, std::uint32_t>;
    std::uint32_t retrigger_;
    std::map<Key, Tick> last_;
    std::size_t merged_{}, suppressed_{}, rejected_{};
};
}
