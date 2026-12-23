#pragma once
#include <haniya/renderer/Renderer.hpp>
#include <functional>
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

// One frame drawn as a window would, without reading anything back.
struct MeasuredFrame {
    renderer::Stats stats;
    double recordMs{}, gpuMs{};  // Uploading, recording and submitting on the CPU; the whole submission on the GPU.
    std::vector<gpu::StageTime> passes;
};

class VulkanObservation {
public:
    VulkanObservation(gpu::Device&, renderer::Materials&, render::Resources&, std::uint32_t width, std::uint32_t height);
    ~VulkanObservation();
    void setEnvironment(std::string skyShader, std::string fogShader, float time);
    void setAtmosphere(std::optional<renderer::Atmosphere> atmosphere);
    void setRenderPipeline(renderer::RenderPipelineDesc pipeline);
    // Changes what the next pictures are drawn with. The observation's own options win over these.
    void setOptions(std::function<void(renderer::Options&)> change);
    // Draw the next pictures as a window would, each on top of the temporal history of the one before.
    // Otherwise every picture starts over and is drawn until that history has settled, so it depends
    // on nothing but its frame.
    void setLive(bool live);
    // Drawn over every colour picture, after the frame.
    using Overlay = std::function<render::Status(gpu::CommandList&, gpu::TextureHandle target, const render::Frame&)>;
    void setOverlay(Overlay overlay);
    // Takes part in the last draw of every picture: before it, after it in the same list, and when that is submitted.
    struct Companion {
        std::function<void(renderer::Options&)> before;
        std::function<render::Status(renderer::Renderer&, gpu::CommandList&, const std::shared_ptr<const render::Frame>&, const renderer::Options&, renderer::Stats&)> after;
        std::function<void(gpu::Ticket)> submitted;
    };
    void setCompanion(Companion companion);
    // Needs a device with DeviceOptions::stageTiming. Waits for the GPU.
    render::Result<MeasuredFrame> measure(const render::Frame& frame);
    render::Status enqueue(std::shared_ptr<const render::Frame>, bool frustumCulling = true);
    render::Result<ObservedFrame> read(render::FrameKey);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
