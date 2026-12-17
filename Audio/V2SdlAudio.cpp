#include "V2SdlAudio.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace haniya {
namespace {
constexpr int kSampleRate = 48000;
constexpr int kFramesPerTick = kSampleRate / 60;
}

V2SdlAudio::V2SdlAudio(const std::filesystem::path& projectRoot, const std::map<std::string, std::string>& sounds) {
    const SDL_AudioSpec target{SDL_AUDIO_S16, 2, kSampleRate};
    for (const auto& [name, rel] : sounds) {
        const auto full = projectRoot / rel;
        SDL_AudioSpec srcSpec{};
        Uint8* raw = nullptr;
        Uint32 rawLen = 0;
        if (!SDL_LoadWAV(full.string().c_str(), &srcSpec, &raw, &rawLen)) {
            std::fprintf(stderr, "Audio cue '%s' failed to load (%s): %s\n", name.c_str(), rel.c_str(), SDL_GetError());
            continue;
        }
        Uint8* converted = nullptr;
        int convertedLen = 0;
        if (SDL_ConvertAudioSamples(&srcSpec, raw, static_cast<int>(rawLen), &target, &converted, &convertedLen) &&
            converted && convertedLen > 0) {
            std::vector<std::int16_t> samples(static_cast<std::size_t>(convertedLen) / sizeof(std::int16_t));
            std::memcpy(samples.data(), converted, samples.size() * sizeof(std::int16_t));
            clips_[name] = std::move(samples);
        }
        SDL_free(converted);
        SDL_free(raw);
    }

    initialized_ = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (!initialized_) {
        unavailable();
        return;
    }
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &target, nullptr, nullptr);
    if (!stream_ || !SDL_ResumeAudioStreamDevice(stream_)) unavailable();
}

V2SdlAudio::~V2SdlAudio() { close(); }

void V2SdlAudio::close() {
    if (stream_) SDL_DestroyAudioStream(stream_);
    stream_ = nullptr;
    if (initialized_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    initialized_ = false;
}

void V2SdlAudio::unavailable() {
    std::fprintf(stderr, "Audio output unavailable; continuing silently: %s\n", SDL_GetError());
    close();
}

void V2SdlAudio::trigger(std::string_view cue, float gain, float pan) {
    if (!stream_) return;
    auto it = clips_.find(cue);
    if (it == clips_.end() || it->second.empty()) return;
    gain = std::clamp(gain, 0.0f, 1.0f);
    pan = std::clamp(pan, -1.0f, 1.0f);
    const float angle = (pan + 1.0f) * 0.78539816f;
    auto& v = voices_[nextVoice_++ % voices_.size()];
    v.clip = &it->second;
    v.cursor = 0;
    v.left = gain * std::cos(angle);
    v.right = gain * std::sin(angle);
}

void V2SdlAudio::tick() {
    if (!stream_) return;
    constexpr int kBytes = kFramesPerTick * 2 * static_cast<int>(sizeof(std::int16_t));
    const int queued = SDL_GetAudioStreamQueued(stream_);
    if (queued < 0) return unavailable();
    if (queued > 3 * kBytes) return;

    std::array<std::int16_t, kFramesPerTick * 2> block{};
    for (int f = 0; f < kFramesPerTick; ++f) {
        float l = 0.0f, r = 0.0f;
        for (auto& v : voices_) {
            if (!v.clip || v.cursor + 1 >= v.clip->size()) {
                v.clip = nullptr;
                continue;
            }
            l += static_cast<float>((*v.clip)[v.cursor]) * v.left;
            r += static_cast<float>((*v.clip)[v.cursor + 1]) * v.right;
            v.cursor += 2;
        }
        block[static_cast<std::size_t>(f * 2)] = static_cast<std::int16_t>(std::clamp(l, -32768.0f, 32767.0f));
        block[static_cast<std::size_t>(f * 2 + 1)] = static_cast<std::int16_t>(std::clamp(r, -32768.0f, 32767.0f));
    }
    if (!SDL_PutAudioStreamData(stream_, block.data(), kBytes)) unavailable();
}

}  // namespace haniya
