#pragma once
// Software mixer without a device: voices, buses, fades and a peak limiter. The audio thread
// calls mix(); every other call may come from the game thread.
#include <haniya/systems/Audio.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <mutex>
#include <utility>
#include <vector>

namespace haniya::systems {

// Interleaved mono or stereo samples at their own rate. Exactly one of the three is used:
// 16-bit sources stay 16-bit, anything finer is float, and `shared` borrows samples kept elsewhere.
struct SoundClip {
    std::uint32_t rate = 48000, channels = 2;
    std::vector<std::int16_t> pcm16;
    std::vector<float> pcm;
    std::shared_ptr<const std::vector<float>> shared{};
    std::optional<std::pair<std::uint64_t, std::uint64_t>> loop{};  // First and last frame of what repeats; all of it without. The start is heard once.
    std::size_t frames() const noexcept { return (shared ? shared->size() : pcm16.empty() ? pcm.size() : pcm16.size()) / channels; }
    double seconds() const noexcept { return double(frames()) / rate; }
    float at(std::size_t frame, std::uint32_t channel) const noexcept {
        const auto i = frame * channels + (channels > 1 ? channel : 0);
        return shared ? (*shared)[i] : pcm16.empty() ? pcm[i] : float(pcm16[i]) * (1.0f / 32768.0f);
    }
};

// What somebody else adds to the sound and does with it. Called for every block once for each stage, while the mixer is locked.
struct MixBlock {
    enum class Stage : std::uint8_t { Sounds, Buses, Master };
    struct Bus {
        float* samples;  // Left and right in turn, before the gain of the bus.
        float gain;      // Fades and pauses included; that of "master" comes on top.
        bool halted;     // Paused, so what plays there stands still.
    };
    Stage stage;
    std::uint32_t rate, frames;
    bool patient;  // Nobody listens: rather take the time than leave something out.
    std::function<Bus(std::string_view name)> bus;
};
using MixPart = std::function<void(const MixBlock&)>;

class Mixer {
public:
    struct Stats {
        std::size_t active{};               // Voices holding a sound, paused ones included.
        std::uint64_t started{}, stolen{};  // Stolen: a playing sound gave up its voice.
        std::uint64_t refused{};            // No voice free and every playing sound mattered more.
        float limiterGain = 1;              // Below 1 while peaks are being held back.
        std::uint64_t starved{};            // Times that a stream which was playing had nothing left.
    };

    explicit Mixer(std::uint32_t voices, std::uint32_t outputRate = 48000);

    // Sounds already playing keep the clip they started with.
    void add(std::string cue, SoundClip clip);
    // A sound whose samples come while it plays: silent whenever they run out, until `end`. One voice plays it at a time.
    void open(std::string cue, std::uint32_t rate, std::uint32_t channels);
    void feed(std::string_view cue, std::span<const float> samples);
    void end(std::string_view cue);
    void remove(std::string_view cue);
    std::vector<std::pair<std::string, std::size_t>> levels() const;  // Frames that each open one still has to play.
    bool knows(std::string_view cue) const;
    void play(const AudioCue& cue);
    void control(const SoundControl& control);
    // Takes part in every mix until what it returned is gone.
    [[nodiscard]] std::shared_ptr<void> attach(MixPart part);
    // Overwrites out with interleaved stereo within -1..1.
    void mix(std::span<float> out, bool patient = false);
    Stats stats() const;

private:
    // A value that moves linearly to its target.
    struct Ramp {
        float value = 1, target = 1, step = 0;
        void to(float next, float frames) noexcept;
        void advance() noexcept;
    };
    struct Stream {
        SoundClip clip;       // What is still to play, and one frame before it.
        double position{};    // In the clip. Stays when the voice stops.
        bool ended{}, starved = true;
    };
    struct Voice {
        std::shared_ptr<const SoundClip> clip;
        std::shared_ptr<Stream> stream;  // Holds the clip.
        std::vector<std::uint64_t> ids;  // Merged requests share a voice.
        std::size_t bus{};
        double position{};               // Of a clip; a stream has its own.
        Ramp gain, pan, rate, envelope;
        std::int32_t priority{};
        std::uint64_t order{};
        bool loop{}, paused{}, stopping{};
        bool audible() const noexcept { return clip != nullptr; }
    };
    struct Bus {
        std::string name;
        Ramp gain, envelope;
        bool paused{};
        std::vector<float> block{};  // What plays there now.
        bool halted() const noexcept { return paused && envelope.value == 0; }
    };

    void run(MixBlock::Stage stage, bool patient);
    std::size_t busNamed(std::string_view name);
    Voice* claim(std::int32_t priority, float gain);
    bool ready(Stream& stream);
    float frames(float seconds) const noexcept { return seconds * float(rate_); }

    mutable std::mutex lock_;
    std::uint32_t rate_;
    std::map<std::string, std::shared_ptr<const SoundClip>, std::less<>> clips_;
    std::map<std::string, std::shared_ptr<Stream>, std::less<>> streams_;
    std::vector<Voice> voices_;
    std::vector<Bus> buses_;  // buses_[0] is "master".
    std::size_t block_{};     // Samples of a block.
    std::vector<std::shared_ptr<const MixPart>> parts_;
    std::uint64_t order_{};
    float limiter_ = 1;
    Stats stats_;
};
}
