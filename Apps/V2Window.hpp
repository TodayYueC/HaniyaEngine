#pragma once
// Player only: carries out what scripts ask of the window and the frame rate.
#include <haniya/gpu/Gpu.hpp>
#include <haniya/platform/Window.hpp>
#include <haniya/script/Types.hpp>
#include <SDL3/SDL_timer.h>
#include <algorithm>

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

inline world::Status applyWindowRequest(const script::WindowRequest& request, platform::Window& window,
                                        gpu::Swapchain& swapchain, FramePacer& pacer) {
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
    return {};
}

}  // namespace haniya
