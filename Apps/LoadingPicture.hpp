#pragma once
// What a window shows while its game is opened: the image of window.loading and a bar.
#include <haniya/renderer/Renderer.hpp>
#include <haniya/runtime/Session.hpp>
#include <future>

namespace haniya {
class LoadingPicture {
public:
    LoadingPicture(gpu::Device& device, const runtime::ProjectManifest& manifest);

    struct Bar {
        double seconds;              // It moves with them as long as nobody knows how much there is to do.
        std::optional<double> part;  // From 0 to 1.
    };
    // The image comes as soon as it is there.
    void draw(gpu::CommandList& list, gpu::TextureHandle target, gpu::Format format, std::uint32_t width, std::uint32_t height, const std::optional<Bar>& bar);
    const runtime::LoadingPicture& settings() const { return settings_; }
    world::Status problem();  // Waits for the image and says what is wrong with it.

private:
    struct Scene;
    void receive();

    gpu::Device& device_;
    runtime::LoadingPicture settings_;
    std::future<base::Result<render::TextureData>> image_;
    world::Status wrong_;
    std::shared_ptr<Scene> scene_;
};
}  // namespace haniya
