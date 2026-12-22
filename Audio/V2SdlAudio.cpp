#include "V2SdlAudio.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>

namespace haniya {
namespace {
constexpr int outputRate = 48000;

base::Result<systems::SoundClip> loadWave(const std::filesystem::path& file) {
    SDL_AudioSpec source{};
    Uint8* raw = nullptr;
    Uint32 length = 0;
    if (!SDL_LoadWAV(file.string().c_str(), &source, &raw, &length))
        return base::Error{base::ErrorCode::Corrupt, {}, std::string("failed to decode WAV: ") + SDL_GetError()};
    const std::unique_ptr<Uint8, decltype(&SDL_free)> guard(raw, SDL_free);
    // The mixer resamples while it plays, so only the sample type and channel count change here.
    const SDL_AudioSpec target{SDL_AUDIO_F32, std::min(source.channels, 2), source.freq};
    Uint8* converted = nullptr;
    int bytes = 0;
    if (!SDL_ConvertAudioSamples(&source, raw, int(length), &target, &converted, &bytes) || bytes <= 0) {
        SDL_free(converted);
        return base::Error{base::ErrorCode::Corrupt, {}, std::string("failed to convert WAV: ") + SDL_GetError()};
    }
    const std::unique_ptr<Uint8, decltype(&SDL_free)> samples(converted, SDL_free);
    systems::SoundClip clip;
    clip.rate = std::uint32_t(target.freq);
    clip.channels = std::uint32_t(target.channels);
    const auto* first = reinterpret_cast<const float*>(converted);
    clip.pcm.assign(first, first + std::size_t(bytes) / sizeof(float));
    return clip;
}
}  // namespace

void V2SdlAudio::feed(void* self, SDL_AudioStream* stream, int needed, int) {
    if (needed <= 0) return;
    auto& audio = *static_cast<V2SdlAudio*>(self);
    audio.block_.resize((std::size_t(needed) / sizeof(float) + 1) / 2 * 2);
    audio.mixer_.mix(audio.block_);
    SDL_PutAudioStreamData(stream, audio.block_.data(), int(audio.block_.size() * sizeof(float)));
}

base::Result<std::unique_ptr<V2SdlAudio>> V2SdlAudio::create(
    const std::filesystem::path& projectRoot,
    const std::map<std::string, std::string>& sounds,
    std::uint32_t voices) {
    auto audio = std::unique_ptr<V2SdlAudio>(new V2SdlAudio(voices));
    std::error_code ec;
    for (const auto& [name, rel] : sounds) {
        const auto full = projectRoot / rel;
        if (!std::filesystem::is_regular_file(full, ec))
            return base::Error{base::ErrorCode::MissingInput, "sounds." + name, "sound file not found: " + rel};
        auto clip = loadWave(full);
        if (auto* error = std::get_if<base::Error>(&clip)) {
            error->path = "sounds." + name;
            error->message = rel + ": " + error->message;
            return *error;
        }
        audio->mixer_.add(name, std::get<systems::SoundClip>(std::move(clip)));
    }

    audio->initialized_ = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (audio->initialized_) {
        const SDL_AudioSpec target{SDL_AUDIO_F32, 2, outputRate};
        audio->stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &target, feed, audio.get());
    }
    if (!audio->stream_ || !SDL_ResumeAudioStreamDevice(audio->stream_)) {
        std::fprintf(stderr, "Audio output unavailable; continuing silently: %s\n", SDL_GetError());
        audio->close();
    }
    return audio;
}

V2SdlAudio::~V2SdlAudio() { close(); }

void V2SdlAudio::close() {
    if (stream_) SDL_DestroyAudioStream(stream_);  // Waits for a running callback.
    stream_ = nullptr;
    if (initialized_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    initialized_ = false;
}

}  // namespace haniya
