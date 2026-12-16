#pragma once
#include "PlayerSession.hpp"
#include "PlayerHud.hpp"
#include "ViewportSize.hpp"
#include "Audio/SdlPlayback.hpp"
#include "Compatibility/V1/Presentation.hpp"
#include <haniya/platform/Window.hpp>
#include <SDL3/SDL.h>
#include <chrono>

namespace haniya {
// Shared by the two SDL presentations. The host owns the context and swapchain;
// virtual input, tape playback and gameplay remain independent of both.
class SdlPlayer {
    struct Platform {
        Platform() {
            if (auto error = platform::initialize()) throw std::runtime_error(error->message);
        }
        ~Platform() { platform::shutdown(); }
    } platform_;
    using Clock = std::chrono::steady_clock;
    Clock::time_point last_;
    std::uint64_t number_{};

protected:
    std::unique_ptr<platform::Window> window_;
    std::optional<v1::Presentation> scene_;
    std::optional<PlayerHud> hud_;
    bool hidden_;

    SdlPlayer(bool hidden, platform::WindowSurface surface, void (*configure)() = nullptr) : hidden_(hidden) {
        if (configure) configure();
        auto result = platform::Window::create({"HaniyaEngine", width, height, false, hidden, surface});
        if (auto* error = std::get_if<base::Error>(&result)) throw std::runtime_error(error->message);
        window_ = std::get<std::unique_ptr<platform::Window>>(std::move(result));
    }

    std::shared_ptr<const render::Frame> snapshot(const Simulation& game, PlayerOverlay overlay) {
        return scene_->frame(game, ++number_, [&](render::World& world, render::EntityHandle camera) {
            hud_->update(world, camera, game, overlay);
        });
    }

public:
    std::filesystem::path directory() const {
        const auto* path = SDL_GetBasePath();
        if (!path) throw std::runtime_error(SDL_GetError());
        return std::filesystem::u8path(path);
    }

    void open(const Scene& initial, const std::filesystem::path& file) {
        scene_.emplace(initial, file);
        hud_.emplace(scene_->resources(), directory() / "fonts/NotoSans-Regular.ttf");
        last_ = Clock::now();
    }

    PlayerInput poll() {
        PlayerInput input;
        for (const auto& event : window_->poll()) {
            if (std::holds_alternative<platform::QuitEvent>(event) ||
                std::holds_alternative<platform::CloseEvent>(event)) input.quit = true;
            if (const auto* key = std::get_if<platform::KeyEvent>(&event); key && key->down && !key->repeat) {
                input.quit |= key->key == platform::Key::Escape;
                input.restart |= key->scancode == SDL_SCANCODE_R;
                input.pause |= key->key == platform::Key::Space;
                input.step |= key->key == platform::Key::Right;
            }
        }
        const auto* keys = SDL_GetKeyboardState(nullptr);
        input.movement = {float(keys[SDL_SCANCODE_D] - keys[SDL_SCANCODE_A]),
                          float(keys[SDL_SCANCODE_W] - keys[SDL_SCANCODE_S])};
        const auto now = Clock::now();
        input.elapsed = std::chrono::duration<double>(now - last_).count();
        last_ = now;
        return input;
    }
};
}
