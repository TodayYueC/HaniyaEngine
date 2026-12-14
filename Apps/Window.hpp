#pragma once
#include "Engine/Simulation.hpp"
#include "Graphics/Viewport.hpp"
#include <stdexcept>

namespace haniya {
inline constexpr int width = 960, height = 540;
struct Window {
    explicit Window(const char* title, bool hidden = false) {
        SetTraceLogLevel(LOG_NONE);
        SetConfigFlags(hidden ? FLAG_WINDOW_HIDDEN : FLAG_MSAA_4X_HINT);
        InitWindow(width, height, title);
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

inline void drawGame(const Simulation& game) {
    drawScene(game.world(), viewCamera(game.world().camera), width, height);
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
    DrawText("WASD   MOVE       R   RESTART", 64, height - 38, 16, muted);
    DrawText("AVOID RED", 636, height - 38, 16, coral);
    DrawText("GOAL", 814, height - 38, 16, {255,193,102,255});
    DrawCircle(880, height - 30, 8, {255,193,102,255});
}
}
