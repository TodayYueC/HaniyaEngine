#include "Window.hpp"
#include "Audio/Playback.hpp"
#include "Engine/Replay.hpp"
#include <charconv>
#include <cstdio>
#include <filesystem>

int main(int argc, char** argv) try {
    using namespace haniya;
    const std::string_view mode = argc > 1 ? argv[1] : "";
    const bool verify = mode == "--verify-win", smoke = mode == "--smoke";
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
    if (usesTape ? (argc != 3 && argc != 4) :
        (argc > 2 || (!smoke && mode.starts_with("--"))))
        throw std::invalid_argument("player [scene.json | --smoke | (--record|--replay|--verify-win) tape.json [scene.json]]");
    if (record && std::filesystem::exists(argv[2]))
        throw std::invalid_argument("recording already exists; choose a new filename");
    Window window("Haniya Player", smoke || verify);
    auto file = std::filesystem::path(GetApplicationDirectory()) / "scene.json";
    if (argc == 4 || (!smoke && argc == 2)) file = std::filesystem::path(argv[argc-1]);
    const auto initial = load(file);
    InputTape tape;
    if (playback || verify) tape = InputTape::load(initial,argv[2]);
    RenderAssets assets(initial, file, RenderAssets::Usage::Game);
    Simulation game(initial);
    std::optional<Playback> audio;
    if (verify || smoke) (void)SoundBank(initial,file);
    else audio.emplace(initial,file);
    if (verify) {
        tape.play(game);
        BeginDrawing();
        drawGame(game, assets);
        EndDrawing();
        if (game.objectives().outcome() != Outcome::Won) {
            std::fprintf(stderr, "Replay did not win the installed scene\n");
            return 2;
        }
        std::printf("Won at tick %llu\n", static_cast<unsigned long long>(game.objectives().events().back().tick));
        return 0;
    }
    bool paused = false;
    do {
        if (IsKeyPressed(KEY_R)) {
            game = Simulation(initial);
            if (audio) audio->reset();
            if (record) tape.reset();
            if (playback) tape.rewind();
            paused = false;
        }
        if (playback && IsKeyPressed(KEY_SPACE)) paused = !paused;
        if (record) tape.record(game, GetFrameTime(), keyboard(), stop);
        else if (playback) {
            if (!paused) tape.advance(game, GetFrameTime());
            else if (IsKeyPressed(KEY_RIGHT)) tape.play(game,1);
        } else game.advance(smoke ? tickSeconds : GetFrameTime(), keyboard());
        if (audio) audio->update(game);
        BeginDrawing();
        drawGame(game, assets);
        if (record || playback) {
            DrawRectangle(8,56,218,26,{13,22,39,240});
            const auto label = record ? "REC" : paused ? "PAUSED" : "REPLAY";
            DrawText(TextFormat("%s   %i / %i",label,int(game.ticks()),
                     int(record ? stop : tape.size())),16,61,16,record ? ORANGE : WHITE);
        }
        EndDrawing();
        if ((record && tape.size() == stop) || (playback && game.ticks() == tape.size())) break;
    } while (!smoke && !WindowShouldClose());
    if (record) {
        tape.save(initial,argv[2]);
        std::printf("Recorded %zu ticks to %s\n", tape.size(),argv[2]);
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
