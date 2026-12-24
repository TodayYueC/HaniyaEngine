#pragma once
// Brings what other threads load to the graphics card before the game hears of it, so that showing it takes no time.
// Those threads end before it does.
#include <haniya/renderer/Renderer.hpp>
#include <haniya/script/Types.hpp>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace haniya {
class GpuLoader {
public:
    GpuLoader(renderer::GpuDevice& objects, render::DeviceCache& cache, renderer::Renderer& renderer) : objects_(objects), cache_(cache), renderer_(renderer) {}
    GpuLoader(const GpuLoader&) = delete;

    // Any thread. Returns when the graphics card has it, or as soon as `stopped` says so. What fails here is tried again
    // when it is drawn, and reported then. The thread that draws does not wait for itself.
    void load(const script::Arriving& what, const std::function<bool()>& stopped);
    // Any thread but the one that draws: all that `resources` hold, as long as there is room for more than frames need.
    void bring(const render::Resources& resources, const gpu::Device& device, script::Opening& progress);
    void pump();  // Before every frame, on the thread that draws.

private:
    template<class Data> void bring(const std::shared_ptr<const Data>& data);
    struct Request {
        const script::Arriving* what;
        std::function<bool()> ready;  // Once pump() has asked for the pipelines.
        bool done = false;
    };
    renderer::GpuDevice& objects_;
    render::DeviceCache& cache_;
    renderer::Renderer& renderer_;
    const std::thread::id owner_ = std::this_thread::get_id();
    std::mutex lock_;
    std::condition_variable changed_;
    std::vector<std::pair<std::shared_ptr<const void>, std::shared_ptr<renderer::GpuDevice::Loaded>>> arrived_;
    std::deque<std::shared_ptr<Request>> requests_;
};
}  // namespace haniya
