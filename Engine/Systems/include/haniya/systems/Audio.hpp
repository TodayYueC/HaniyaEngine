#pragma once
#include <haniya/systems/Common.hpp>
#include <map>
#include <optional>
#include <string_view>
#include <tuple>

namespace haniya::systems {

// Written by game systems into the stream core.Audio. cue is a project alias resolved by the mixer.
struct AudioRequest {
    std::string cue;
    EntityHandle source{};
    float gain = 1;      // 1 is the recorded level; more amplifies.
    float pan = 0;       // -1..1
    std::uint64_t id{};  // Names the sound for later SoundControls; 0 for fire and forget.
    float rate = 1;      // Speed and pitch together.
    bool loop = false;
    std::string bus;     // Empty plays straight into "master".
    std::int32_t priority = 0;
    float fadeIn = 0, startAt = 0;  // Seconds.
};

struct AudioCue {
    Tick tick;
    std::string cue;
    EntityHandle source;
    float gain;
    float pan;
    std::vector<std::uint64_t> ids{};  // Of every request merged into this cue.
    float rate = 1;
    bool loop = false;
    std::string bus{};
    std::int32_t priority = 0;
    float fadeIn = 0, startAt = 0;
    bool operator==(const AudioCue&) const = default;
};

// Changes a sound that is playing, or a whole bus. Unset values stay as they are.
struct SoundControl {
    enum class Kind : std::uint8_t { Stop, Pause, Resume, Set, Bus };
    Kind kind = Kind::Stop;
    std::uint64_t id{};
    std::string bus;
    std::optional<float> gain, pan, rate;
    std::optional<bool> loop, paused;
    float fade = 0;  // Seconds.
    bool operator==(const SoundControl&) const = default;
};
constexpr std::string_view controlName(SoundControl::Kind kind) noexcept {
    switch (kind) {
    case SoundControl::Kind::Stop: return "stop";
    case SoundControl::Kind::Pause: return "pause";
    case SoundControl::Kind::Resume: return "resume";
    case SoundControl::Kind::Set: return "set";
    case SoundControl::Kind::Bus: return "bus";
    }
    return "stop";
}

Status installAudio(Simulation& simulation);

// Host-side filter between the simulation and a mixer. Requests of one tick that differ only in
// gain and pan become one cue with the loudest of them; loops always play separately. retriggerTicks suppresses repeats of the same cue and source.
class AudioQueue {
public:
    explicit AudioQueue(std::uint32_t retriggerTicks = 0) : retrigger_(retriggerTicks) {}
    std::vector<AudioCue> collect(Tick tick, std::span<const AudioRequest> requests);
    std::size_t merged() const noexcept { return merged_; }
    std::size_t suppressed() const noexcept { return suppressed_; }
    std::size_t rejected() const noexcept { return rejected_; }

private:
    using Key = std::tuple<std::string, std::uint64_t, std::uint32_t, std::uint32_t, float, std::string, std::int32_t, float, float>;
    std::uint32_t retrigger_;
    std::map<Key, Tick> last_;
    std::size_t merged_{}, suppressed_{}, rejected_{};
};
}
