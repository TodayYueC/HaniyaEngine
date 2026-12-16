#pragma once

#include <haniya/gpu/Gpu.hpp>
#include <imgui.h>

#include <memory>

namespace haniya::studio {

// One main-thread context, one swapchain. Window and device must outlive the UI.
// Poll, acquire a valid image, begin, build widgets, draw, then present that list
// before the next begin. Finish or discard the last list before destruction.
class VulkanUi {
public:
    VulkanUi(platform::Window& window, gpu::Device& device, gpu::Format swapchainFormat);
    ~VulkanUi();

    void begin();
    // Frame-local ID. Keep the sampled texture alive through present.
    ImTextureID texture(gpu::TextureHandle sampledImage);
    // Outside a pass, after rendering the viewport. Clears the swapchain image.
    void draw(gpu::CommandList& list, gpu::TextureHandle swapchainImage);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
