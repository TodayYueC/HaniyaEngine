#include "V2SdlAudio.hpp"
#include <SDL3/SDL.h>
#include <cstdio>

namespace haniya {
namespace {
constexpr int outputRate = 48000;
}  // namespace

void V2SdlAudio::feed(void* self, SDL_AudioStream* stream, int needed, int) {
    if (needed <= 0) return;
    auto& audio = *static_cast<V2SdlAudio*>(self);
    audio.block_.resize((std::size_t(needed) / sizeof(float) + 1) / 2 * 2);
    audio.mixer_.mix(audio.block_);
    SDL_PutAudioStreamData(stream, audio.block_.data(), int(audio.block_.size() * sizeof(float)));
}

bool V2SdlAudio::open() {
    initialized_ = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (initialized_) {
        const SDL_AudioSpec target{SDL_AUDIO_F32, 2, outputRate};
        stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &target, feed, this);
    }
    if (stream_ && SDL_ResumeAudioStreamDevice(stream_)) return true;
    close();
    return false;
}

std::unique_ptr<V2SdlAudio> V2SdlAudio::create(std::uint32_t voices) {
    auto audio = std::unique_ptr<V2SdlAudio>(new V2SdlAudio(voices));
    if (!audio->open()) std::fprintf(stderr, "Audio output unavailable; continuing silently until there is one: %s\n", SDL_GetError());
    return audio;
}

V2SdlAudio::~V2SdlAudio() { close(); }

void V2SdlAudio::pass(double seconds) {
    if (available()) return;
    if ((waited_ += seconds) >= 2) {
        waited_ = 0;
        if (open()) return void(std::fprintf(stderr, "Audio output available\n"));
    }
    owed_ += seconds * outputRate;
    const auto frames = std::size_t(owed_);
    owed_ -= double(frames);
    block_.resize(frames * 2);
    mixer_.mix(block_);
}

void V2SdlAudio::close() {
    if (stream_) SDL_DestroyAudioStream(stream_);  // Waits for a running callback.
    stream_ = nullptr;
    if (initialized_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    initialized_ = false;
}

}  // namespace haniya
