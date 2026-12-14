#include "Window.hpp"
#include <cstdio>
#include <filesystem>

int main(int argc, char** argv) try {
    using namespace haniya;
    const bool smoke = argc == 2 && std::string_view(argv[1]) == "--smoke";
    Window window("Haniya Player", smoke);
    auto file = std::filesystem::path(GetApplicationDirectory()) / "scene.json";
    Simulation game(load(!smoke && argc == 2 ? std::filesystem::path(argv[1]) : file));
    const auto camera = defaultCamera();
    do {
        game.advance(smoke ? tickSeconds : GetFrameTime(), keyboard());
        BeginDrawing();
        drawScene(game.world(), camera, width, height);
        EndDrawing();
    } while (!smoke && !WindowShouldClose());
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
