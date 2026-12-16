#include "Audio/SdlPlayback.hpp"
#include "Engine/Replay.hpp"
#include <SDL3/SDL.h>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace haniya;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while (false)

int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("usage: SdlPlaybackTests <Samples dir>");
    const std::filesystem::path samples = argv[1];
    const auto file = samples/"Switchback.json";
    const auto scene = load(file);
    const auto tape = InputTape::load(scene,samples/"Switchback.loss.json");
    Simulation game(scene);
    tape.play(game);
    CHECK(!game.objectives().events().empty());
    CHECK(game.objectives().events().back().trigger == Trigger::Hazard);

    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,"dummy",SDL_HINT_OVERRIDE));
    CHECK(!SDL_WasInit(SDL_INIT_AUDIO));
    {
        const auto silent = samples/"Orchard.json";
        SdlPlayback empty(load(silent),silent);
        auto muted = scene;
        for (auto& cue : muted.audio) cue.gain = 0;
        SdlPlayback zeroGain(muted,file);
        zeroGain.update(game);
        zeroGain.reset();
        CHECK(!SDL_WasInit(SDL_INIT_AUDIO));
    }
    {
        SdlPlayback playback(scene,file);
        CHECK(SDL_WasInit(SDL_INIT_AUDIO));
        CHECK(std::string(SDL_GetCurrentAudioDriver()) == "dummy");
        playback.update(game); // Catch up after a long gap.
        playback.reset();
        Simulation replay(scene);
        for (const auto input : tape.inputs()) {
            replay.step(input);
            playback.update(replay);
        }
        CHECK(SDL_WasInit(SDL_INIT_AUDIO));
    }
    CHECK(!SDL_WasInit(SDL_INIT_AUDIO));

    // A separate audio owner must survive stream destruction.
    CHECK(SDL_InitSubSystem(SDL_INIT_AUDIO));
    {
        SdlPlayback shared(scene,file);
        shared.update(game);
    }
    CHECK(SDL_WasInit(SDL_INIT_AUDIO));
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    CHECK(!SDL_WasInit(SDL_INIT_AUDIO));

    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,"missing-haniya-driver",SDL_HINT_OVERRIDE));
    {
        SdlPlayback unavailable(scene,file);
        unavailable.update(game);
        unavailable.reset();
        CHECK(!SDL_WasInit(SDL_INIT_AUDIO));
    }
    SDL_Quit();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    SDL_Quit();
    return 1;
}
