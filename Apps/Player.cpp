#include "Window.hpp"
#include "Engine/Replay.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>

int main(int argc, char** argv) try {
    using namespace haniya;
    const bool verify = argc == 3 && std::string_view(argv[1]) == "--verify-win";
    if (argc > 2 && !verify) throw std::invalid_argument("player [scene.json | --smoke | --verify-win replay.json]");
    const bool smoke = argc == 2 && std::string_view(argv[1]) == "--smoke";
    Window window("Haniya Player", smoke || verify);
    auto file = std::filesystem::path(GetApplicationDirectory()) / "scene.json";
    if (!smoke && argc == 2) file = std::filesystem::path(argv[1]);
    const auto initial = load(file);
    RenderAssets assets(initial, file, RenderAssets::Usage::Game);
    Simulation game(initial);
    if (verify) {
        std::ifstream input(argv[2]);
        if (!input) throw std::runtime_error("cannot open replay");
        replay(game, nlohmann::json::parse(input));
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
    do {
        if (IsKeyPressed(KEY_R)) game = Simulation(initial);
        game.advance(smoke ? tickSeconds : GetFrameTime(), keyboard());
        BeginDrawing();
        drawGame(game, assets);
        EndDrawing();
    } while (!smoke && !WindowShouldClose());
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
