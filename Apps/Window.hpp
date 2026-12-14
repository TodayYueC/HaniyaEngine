#pragma once
#include "Engine/Simulation.hpp"
#include "Graphics/Viewport.hpp"
#include <stdexcept>

namespace haniya {
inline constexpr int width = 960, height = 540;
struct Window {
    explicit Window(const char* title, bool hidden = false, int w = width, int h = height, bool resize = false) {
        SetTraceLogLevel(LOG_NONE);
        SetConfigFlags(hidden ? FLAG_WINDOW_HIDDEN : (FLAG_MSAA_4X_HINT | (resize ? FLAG_WINDOW_RESIZABLE : 0)));
        InitWindow(w, h, title);
        if (!IsWindowReady()) throw std::runtime_error("OpenGL window unavailable");
        if (!hidden) SetTargetFPS(60);
    }
    ~Window() { CloseWindow(); }
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
};

inline Input keyboard() {
    return {float(IsKeyDown(KEY_D) - IsKeyDown(KEY_A)),
            float(IsKeyDown(KEY_W) - IsKeyDown(KEY_S))};
}

inline void drawGame(const Simulation& game, const RenderAssets& assets) {
    drawScene(game.world(), assets, viewCamera(game.world().camera), width, height);
    const auto& objectives = game.objectives();
    if (!objectives.active()) return;
    const auto outcome = objectives.outcome();
    const bool ended = outcome != Outcome::Playing;
    const Color mint{95,229,189,255}, coral{255,114,110,255}, muted{151,189,222,255};
    const auto accent = outcome == Outcome::Lost ? coral : mint;
    const auto tick = ended ? objectives.events().back().tick : game.ticks();
    const auto label = outcome == Outcome::Won ? "COMPLETE" :
                       outcome == Outcome::Lost ? "TRY AGAIN" : "IN PLAY";
    DrawRectangle(0, 0, width, 52, {13,22,39,247});
    DrawRectangle(64, 17, 4, 18, accent);
    DrawText(label, 80, 16, 20, accent);
    DrawText(TextFormat("COLLECTED   %i / %i", int(objectives.collected()), int(objectives.required())),
             396, 18, 16, RAYWHITE);
    DrawText(TextFormat("%07.2f s", tick * tickSeconds), 796, 16, 20, muted);
    DrawRectangle(0, height-50, width, 50, {13,22,39,247});
    DrawText("WASD   MOVE       R   RESTART", 64, height - 33, 16, muted);
    const auto hint = ended ? "R   PLAY AGAIN" :
        objectives.collected() < objectives.required() ? "COLLECT ALL ITEMS" : "REACH THE GOAL";
    DrawText(hint, width - 64 - MeasureText(hint, 16), height - 33, 16, accent);
}
}
