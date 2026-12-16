#include "Window.hpp"
#include "Audio/Playback.hpp"
#include "PlayerSession.hpp"

namespace {
using namespace haniya;
struct LegacyDisplay {
    Window window;
    std::optional<RenderAssets> assets;
    explicit LegacyDisplay(bool hidden) : window("HaniyaEngine", hidden) {}
    std::filesystem::path directory() const { return GetApplicationDirectory(); }
    void open(const Scene& initial, const std::filesystem::path& file) {
        assets.emplace(initial, file, RenderAssets::Usage::Game);
    }
    PlayerInput poll() const {
        return {GetFrameTime(), keyboard(), IsKeyPressed(KEY_R), IsKeyPressed(KEY_SPACE),
                IsKeyPressed(KEY_RIGHT), WindowShouldClose()};
    }
    void draw(const Simulation& game, PlayerOverlay overlay) {
        BeginDrawing();
        drawGame(game, *assets);
        if (overlay.mode) {
            DrawRectangle(8,56,218,26,{13,22,39,240});
            DrawText(TextFormat("%s   %i / %i",overlay.mode,int(game.ticks()),int(overlay.length)),
                     16,61,16,std::string_view(overlay.mode) == "REC" ? ORANGE : WHITE);
        }
        EndDrawing();
    }
};
}

int main(int argc, char** argv) {
    return haniya::runPlayer<LegacyDisplay, haniya::Playback>(argc, argv);
}
