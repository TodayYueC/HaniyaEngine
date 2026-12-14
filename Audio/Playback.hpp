#pragma once
#include "Mixer.hpp"
#include "Engine/Simulation.hpp"
#include "raylib.h"

namespace haniya {
// One output stream per running game. No audio device for silent scenes or CLI exports.
class Playback {
public:
    Playback(const Scene& scene, const std::filesystem::path& file);
    ~Playback();
    Playback(const Playback&) = delete;
    Playback& operator=(const Playback&) = delete;
    void update(const Simulation& simulation);
    void reset();
private:
    SoundBank bank_;
    Mixer mixer_;
    AudioStream stream_{};
    bool ownsDevice_ = false;
};
}
