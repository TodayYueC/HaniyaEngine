#pragma once
#include "Engine/Objectives.hpp"
#include <map>

namespace haniya {
inline constexpr unsigned sampleRate = 48000;
inline constexpr unsigned framesPerTick = sampleRate / 60;
using AudioBlock = std::array<std::int16_t,framesPerTick*2>;

class SoundBank {
public:
    SoundBank(const Scene& scene, const std::filesystem::path& sceneFile);
    bool empty() const { return clips_.empty(); }
    nlohmann::json manifest() const;
private:
    friend class Mixer;
    AudioCues cues_;
    std::map<std::string,std::vector<std::int16_t>> clips_;
};

class Mixer {
public:
    explicit Mixer(const SoundBank& bank) : bank_(bank) {}
    // Events are cumulative and sorted by tick. Render sequential 1/60 s blocks.
    void render(std::span<const GameEvent> events, AudioBlock& output);
    void reset();
    std::uint64_t tick() const { return tick_; }
    unsigned dropped() const { return dropped_; }
    std::uint64_t clipped() const { return clipped_; }
private:
    struct Voice {
        std::span<const std::int16_t> samples;
        float left = 0, right = 0;
    };
    const SoundBank& bank_;
    std::array<Voice,32> voices_{};
    std::size_t cursor_ = 0;
    std::uint64_t tick_ = 0, clipped_ = 0;
    unsigned dropped_ = 0;
};

nlohmann::json mixToWave(const SoundBank& bank, std::span<const GameEvent> events,
                         std::uint64_t ticks, const std::filesystem::path& path);
}
