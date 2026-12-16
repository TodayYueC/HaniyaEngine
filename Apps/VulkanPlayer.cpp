#include "PlayerSession.hpp"
#include "PlayerHud.hpp"
#include "ViewportSize.hpp"
#include "Audio/SdlPlayback.hpp"
#include "Compatibility/V1/Presentation.hpp"
#include <haniya/platform/Window.hpp>
#include <haniya/renderer/Baked.hpp>
#include <SDL3/SDL.h>

#include <chrono>
#include <deque>

namespace {
using namespace haniya;
using Clock = std::chrono::steady_clock;

void check(const std::optional<base::Error>& error) {
    if (error) throw std::runtime_error(error->path + ": " + error->message);
}
template<class T> T get(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) check(*error);
    return std::get<T>(std::move(result));
}

struct Platform {
    Platform() { check(platform::initialize()); }
    ~Platform() { platform::shutdown(); }
};

class VulkanDisplay {
    struct Flight {
        gpu::Ticket ticket;
        std::shared_ptr<const render::Frame> snapshot;
    };
    Platform platform_;
    std::unique_ptr<platform::Window> window_;
    std::unique_ptr<gpu::Instance> instance_;
    std::unique_ptr<gpu::Device> device_;
    std::unique_ptr<gpu::Swapchain> swapchain_;
    std::unique_ptr<renderer::Materials> materials_;
    renderer::GpuDevice objects_;
    render::DeviceCache cache_;
    renderer::Renderer renderer_;
    std::optional<v1::Presentation> scene_;
    std::optional<PlayerHud> hud_;
    std::deque<Flight> flights_;
    std::uint64_t number_{};
    Clock::time_point last_;
    bool hidden_;

    void retire() {
        while (!flights_.empty() && device_->done(flights_.front().ticket)) {
            cache_.complete(flights_.front().snapshot->key.frame, scene_->resources());
            flights_.pop_front();
        }
    }

public:
    explicit VulkanDisplay(bool hidden)
        : window_(get(platform::Window::create({"HaniyaEngine", width, height, false, hidden, platform::WindowSurface::Vulkan}))),
          instance_(get(gpu::Instance::create({false, true}))),
          device_(get(instance_->createDevice())),
          swapchain_(get(device_->createSwapchain(*window_))),
          materials_(get(renderer::bakedMaterials())), objects_(*device_), cache_(objects_),
          renderer_(*device_, objects_, cache_, *materials_), hidden_(hidden) {}

    ~VulkanDisplay() {
        (void)device_->waitIdle();
        retire();
    }

    std::filesystem::path directory() const {
        const auto* base = SDL_GetBasePath();
        if (!base) throw std::runtime_error(SDL_GetError());
        return std::filesystem::u8path(base);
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

    void draw(const Simulation& game, PlayerOverlay overlay) {
        auto target = get(swapchain_->acquire());
        retire();
        if (!target) {
            if (hidden_) throw std::runtime_error("no drawable swapchain image");
            SDL_Delay(16);
            return;
        }
        auto frame = scene_->frame(game, ++number_, [&](render::World& world, render::EntityHandle camera) {
            hud_->update(world, camera, game, overlay);
        });
        check(cache_.prepare(*frame));
        auto commands = device_->commands();
        auto stats = get(renderer_.draw(*frame, commands, target));
        if (!stats.fallbacks.empty()) throw std::runtime_error("missing player shader: " + stats.fallbacks.front());
        gpu::Ticket ticket;
        check(swapchain_->present(std::move(commands), &ticket));
        flights_.push_back({ticket, std::move(frame)});
    }
};
}

int main(int argc, char** argv) {
    return haniya::runPlayer<VulkanDisplay, haniya::SdlPlayback>(argc, argv);
}
