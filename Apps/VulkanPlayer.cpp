#include "SdlPlayer.hpp"
#include "V2VulkanPlayer.hpp"
#include <haniya/renderer/Baked.hpp>
#include <deque>

namespace {
using namespace haniya;

void check(const std::optional<base::Error>& error) {
    if (error) throw std::runtime_error(error->path + ": " + error->message);
}
template<class T> T get(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) check(*error);
    return std::get<T>(std::move(result));
}

class VulkanDisplay : public SdlPlayer {
    struct Flight {
        gpu::Ticket ticket;
        std::shared_ptr<const render::Frame> snapshot;
    };
    std::unique_ptr<gpu::Instance> instance_;
    std::unique_ptr<gpu::Device> device_;
    std::unique_ptr<gpu::Swapchain> swapchain_;
    std::unique_ptr<renderer::Materials> materials_;
    renderer::GpuDevice objects_;
    render::DeviceCache cache_;
    renderer::Renderer renderer_;
    std::deque<Flight> flights_;

    void retire() {
        while (!flights_.empty() && device_->done(flights_.front().ticket)) {
            cache_.complete(flights_.front().snapshot->key.frame, scene_->resources());
            flights_.pop_front();
        }
    }

public:
    explicit VulkanDisplay(bool hidden)
        : SdlPlayer(hidden, platform::WindowSurface::Vulkan),
          instance_(get(gpu::Instance::create({false, true}))),
          device_(get(instance_->createDevice())),
          swapchain_(get(device_->createSwapchain(*window_))),
          materials_(get(renderer::bakedMaterials())), objects_(*device_), cache_(objects_),
          renderer_(*device_, objects_, cache_, *materials_) {}

    ~VulkanDisplay() {
        (void)device_->waitIdle();
        retire();
    }

    void draw(const Simulation& game, PlayerOverlay overlay) {
        auto target = get(swapchain_->acquire());
        retire();
        if (!target) {
            if (hidden_) throw std::runtime_error("no drawable swapchain image");
            SDL_Delay(16);
            return;
        }
        auto frame = snapshot(game, overlay);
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
    if (haniya::shouldRunV2Player(argc, argv))
        return haniya::runV2VulkanPlayer(argc, argv);
    return haniya::runPlayer<VulkanDisplay, haniya::SdlPlayback>(argc, argv);
}
