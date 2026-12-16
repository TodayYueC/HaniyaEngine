#include "SdlPlayback.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>

namespace haniya {
SdlPlayback::SdlPlayback(const Scene& scene, const std::filesystem::path& file)
    : bank_(scene,file), mixer_(bank_) {
    if (bank_.empty() || std::none_of(scene.audio.begin(),scene.audio.end(),[](const Cue& cue) {
        return !cue.path.empty() && cue.gain != 0;
    })) return;

    // Take our own reference even if another SDL user already initialized audio.
    initialized_ = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (!initialized_) {
        unavailable();
        return;
    }
    const SDL_AudioSpec spec{SDL_AUDIO_S16,2,sampleRate};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,&spec,nullptr,nullptr);
    if (!stream_ || !SDL_ResumeAudioStreamDevice(stream_)) unavailable();
}

SdlPlayback::~SdlPlayback() {
    close();
}

void SdlPlayback::close() {
    // Destroying a stream opened by SDL_OpenAudioDeviceStream also closes its device.
    if (stream_) SDL_DestroyAudioStream(stream_);
    stream_ = nullptr;
    if (initialized_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    initialized_ = false;
}

void SdlPlayback::unavailable() {
    std::fprintf(stderr,"Audio output unavailable; continuing without sound: %s\n",SDL_GetError());
    close();
}

void SdlPlayback::reset() {
    mixer_.reset();
    if (stream_ && !SDL_ClearAudioStream(stream_)) unavailable();
}

void SdlPlayback::update(const Simulation& simulation) {
    if (!stream_) return;
    const auto events = simulation.objectives().events();
    AudioBlock block;
    // Advance voices past a hitch without queuing stale audio.
    while (mixer_.tick() + 6 < simulation.ticks()) mixer_.render(events,block);
    constexpr int bytes = sizeof(AudioBlock);
    while (mixer_.tick() < simulation.ticks()) {
        const int queued = SDL_GetAudioStreamQueued(stream_);
        if (queued < 0) return unavailable();
        if (queued > 3*bytes) break;
        mixer_.render(events,block);
        if (!SDL_PutAudioStreamData(stream_,block.data(),bytes)) return unavailable();
    }
}
}
