#pragma once
#include <haniya/renderer/Renderer.hpp>
#include <memory>

namespace haniya {
// Each readback owns its exact source snapshot. No World or UI is consulted on completion.
struct ObservedFrame {
    std::shared_ptr<const render::Frame> frame;
    renderer::Stats stats;
    std::uint32_t width{}, height{};
    std::vector<std::uint8_t> rgba;
    std::vector<std::uint32_t> ids;
    std::vector<float> depth;
};

class VulkanObservation {
public:
    VulkanObservation(gpu::Device&, renderer::Materials&, render::Resources&, std::uint32_t width, std::uint32_t height);
    ~VulkanObservation();
    void setEnvironment(std::string skyShader, std::string fogShader, float time);
    void setAtmosphere(std::optional<renderer::Atmosphere> atmosphere);
    void setRenderPipeline(renderer::RenderPipelineDesc pipeline);
    render::Status enqueue(std::shared_ptr<const render::Frame>, bool frustumCulling = true);
    render::Result<ObservedFrame> read(render::FrameKey);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
