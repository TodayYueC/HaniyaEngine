#pragma once
#include "Mixer.hpp"
#include "Engine/Simulation.hpp"

struct SDL_AudioStream;

namespace haniya {
class SdlPlayback {
public:
    SdlPlayback(const Scene& scene, const std::filesystem::path& file);
    ~SdlPlayback();
    SdlPlayback(const SdlPlayback&) = delete;
    SdlPlayback& operator=(const SdlPlayback&) = delete;
    void update(const Simulation& simulation);
    void reset();

private:
    void close();
    void unavailable();

    SoundBank bank_;
    Mixer mixer_;
    SDL_AudioStream* stream_ = nullptr;
    bool initialized_ = false;
};
}
