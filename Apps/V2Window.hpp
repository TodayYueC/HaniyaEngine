#pragma once
// Player only: carries out what scripts ask of the window and the frame rate.
#include <haniya/gpu/Gpu.hpp>
#include <haniya/platform/Window.hpp>
#include <haniya/script/Types.hpp>
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <cstdio>

namespace haniya {

// Holds frames back to a rate. Time already spent counts, and a late frame does not make the next ones rush.
class FramePacer {
public:
    void limit(float framesPerSecond) noexcept { period_ = framesPerSecond > 0 ? std::uint64_t(1e9 / double(framesPerSecond)) : 0; }
    void wait() {
        if (!period_) return;
        const auto now = SDL_GetTicksNS();
        next_ = std::max(next_ + period_, now);
        if (next_ > now + period_) next_ = now + period_;
        if (next_ > now) SDL_DelayPrecise(next_ - now);
    }

private:
    std::uint64_t period_{}, next_{};
};

// What the main loop answers after the step.
struct LoopRequests { bool quit = false, clipboard = false; };

inline world::Status applyWindowRequest(const script::WindowRequest& request, platform::Window& window,
                                        gpu::Swapchain& swapchain, FramePacer& pacer, LoopRequests& loop) {
    if (request.title) window.setTitle(*request.title);
    if (request.fullscreen && *request.fullscreen != window.fullscreen())
        if (auto error = window.setFullscreen(*request.fullscreen)) return error;
    if (request.width) window.setSize(*request.width, *request.height);
    if (request.mouseLocked)
        if (auto error = window.setMouseLocked(*request.mouseLocked)) return error;
    if (request.cursor)
        if (auto error = window.setCursor(*request.cursor)) return error;
    if (request.vsync) swapchain.setVsync(*request.vsync);
    if (request.maxFps) pacer.limit(*request.maxFps);
    if (request.textInput) {
        if (const auto& area = *request.textInput)
            if (auto error = window.setTextField({area->x, area->y, area->width, area->height, area->cursor})) return error;
        if (window.textInput() != request.textInput->has_value())
            if (auto error = window.setTextInput(request.textInput->has_value())) return error;
    }
    // Another program can hold the clipboard; the game goes on without it.
    if (request.clipboard)
        if (auto error = platform::setClipboard(*request.clipboard)) std::fprintf(stderr, "clipboard: %s\n", error->message.c_str());
    loop.clipboard |= request.requestClipboard;
    loop.quit |= request.quit;
    return {};
}

}  // namespace haniya
