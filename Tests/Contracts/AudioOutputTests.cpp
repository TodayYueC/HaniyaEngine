// The sound output comes, goes and comes back while a game plays. SDL's driver without a device stands for a real one.
#include "Audio/V2SdlAudio.hpp"
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdio>
#include <stdexcept>
#include <string>

// What SDL's drivers call when a device is unplugged; not in its public headers.
struct SDL_AudioDevice;
extern "C" {
SDL_AudioDevice* SDL_FindPhysicalAudioDeviceByCallback(bool (*callback)(SDL_AudioDevice*, void*), void* userdata);
void SDL_AudioDeviceDisconnected(SDL_AudioDevice* device);
}

namespace {
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while (false)

template<class F> bool soon(F&& holds) {
    for (int i = 0; i < 300; ++i, SDL_Delay(10)) if (holds()) return true;
    return false;
}
}

int main() try {
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "there is none");
    auto audio = haniya::V2SdlAudio::create(8);
    CHECK(!audio->available());
    std::atomic<std::uint64_t> played = 0;
    auto count = audio->mixer().attach([&](const haniya::systems::MixBlock& block) {
        if (block.stage == haniya::systems::MixBlock::Stage::Sounds) played += block.frames;
    });
    audio->pass(.5);
    CHECK(played == 24000 && !audio->available());  // Time goes on without one.
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    audio->pass(1);
    CHECK(!audio->available());
    audio->pass(1);
    CHECK(audio->available());
    auto before = played.load();
    CHECK(soon([&] { return played > before; }));

    auto* device = SDL_FindPhysicalAudioDeviceByCallback([](SDL_AudioDevice*, void*) { return true; }, nullptr);
    CHECK(device);
    SDL_AudioDeviceDisconnected(device);
    before = played;
    CHECK(soon([&] { return played > before + 9600; }));  // Nobody hears it, and it goes on.
    audio->pass(1);                                       // Not twice as fast.
    CHECK(audio->available());
    count.reset();
    std::puts("audio output tests passed");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAILED: %s\n", e.what());
    return 1;
}
