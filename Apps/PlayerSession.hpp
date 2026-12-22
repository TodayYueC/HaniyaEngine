#pragma once
#include "Audio/Mixer.hpp"
#include "Engine/Replay.hpp"

#include <charconv>
#include <chrono>
#include <cstdio>
#include <optional>

namespace haniya {
struct PlayerInput {
    double elapsed{};
    Input movement{};
    bool restart{}, pause{}, step{}, quit{};
};

struct PlayerOverlay {
    const char* mode{};
    std::size_t length{};
};

// Both desktop hosts run the same game, tape and exit rules. The display owns
// window events and presentation; neither the simulation nor the tape knows it.
template<class Display, class Audio>
int runPlayer(int argc, char** argv) try {
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    const std::string_view mode = argc > 1 ? argv[1] : "";
    const bool startup = mode == "--startup";
    const bool verify = mode == "--verify-win", smoke = mode == "--smoke" || startup;
    const bool record = mode == "--record", playback = mode == "--replay";
    const bool usesTape = record || playback || verify;
    auto stop = InputTape::limit;
    if (record && argc >= 5 && std::string_view(argv[argc-2]) == "--ticks") {
        const std::string_view arg = argv[argc-1];
        const auto end = arg.data() + arg.size();
        const auto parsed = std::from_chars(arg.data(),end,stop);
        if (parsed.ec != std::errc{} || parsed.ptr != end || stop == 0 || stop > InputTape::limit)
            throw std::invalid_argument("--ticks expects 1..36000");
        argc -= 2;
    }
    if (usesTape ? (argc != 3 && argc != 4) : (argc > 2 || (!smoke && mode.starts_with("--"))))
        throw std::invalid_argument("player [scene.json | --smoke | --startup | (--record|--replay|--verify-win) tape.json [scene.json]]");
    if (record && std::filesystem::exists(argv[2]))
        throw std::invalid_argument("recording already exists; choose a new filename");
    Display display(smoke || verify);
    auto file = display.directory() / "scene.json";
    if (argc == 4 || (!smoke && argc == 2)) file = std::filesystem::path(argv[argc-1]);
    const auto initial = load(file);
    InputTape tape;
    if (playback || verify) tape = InputTape::load(initial,argv[2]);
    display.open(initial, file);
    Simulation game(initial);
    std::optional<Audio> audio;
    if (verify || smoke) (void)SoundBank(initial,file);
    else audio.emplace(initial,file);
    const auto ready = Clock::now();
    if (verify) {
        tape.play(game);
        display.draw(game, {});
        if (game.objectives().outcome() != Outcome::Won) {
            std::fprintf(stderr, "Replay did not win the installed scene\n");
            return 2;
        }
        std::printf("Won at tick %llu\n", static_cast<unsigned long long>(game.objectives().events().back().tick));
        return 0;
    }
    bool paused = false;
    for (;;) {
        const auto input = display.poll();
        if (input.quit && !smoke) break;
        if (input.restart) {
            game = Simulation(initial);
            if (audio) audio->reset();
            if (record) tape.reset();
            if (playback) tape.rewind();
            paused = false;
        }
        if (playback && input.pause) paused = !paused;
        if (record) tape.record(game, input.elapsed, input.movement, stop);
        else if (playback) {
            if (!paused) tape.advance(game, input.elapsed);
            else if (input.step) tape.play(game,1);
        } else game.advance(smoke ? tickSeconds : input.elapsed, input.movement);
        if (audio) audio->update(game);
        PlayerOverlay overlay;
        if (record || playback)
            overlay = {record ? "REC" : paused ? "PAUSED" : "REPLAY", record ? stop : tape.size()};
        display.draw(game, overlay);
        if (startup) {
            const auto presented = Clock::now();
            std::printf("{\"readyMs\":%.3f,\"firstPresentMs\":%.3f}\n",
                        std::chrono::duration<double,std::milli>(ready-start).count(),
                        std::chrono::duration<double,std::milli>(presented-start).count());
        }
        if (smoke || (record && tape.size() == stop) || (playback && game.ticks() == tape.size())) break;
    }
    if (record) {
        tape.save(initial,argv[2]);
        std::printf("Recorded %zu ticks to %s\n", tape.size(), argv[2]);
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
}
