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
}
