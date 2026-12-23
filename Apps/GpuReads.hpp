#pragma once
// Answers what scripts ask the graphics card with ctx.pick, ctx.readTexture and the like, along with the pictures of a game.
#include <haniya/renderer/Renderer.hpp>
#include <haniya/script/Outside.hpp>
#include <map>
#include <memory>
#include <vector>

namespace haniya {
class GpuReads {
public:
    explicit GpuReads(gpu::Device& device) : device_(device) {}
    ~GpuReads();
    GpuReads(const GpuReads&) = delete;
    GpuReads& operator=(const GpuReads&) = delete;

    void ask(script::GpuRequest request) { asked_.push_back(std::move(request)); }
    bool waiting() const { return !asked_.empty(); }  // For a picture.

    // Around one Renderer::draw that is to answer them: before it, after it in the same list, and once the list is submitted.
    void before(renderer::Options& options);
    render::Status after(renderer::Renderer& renderer, gpu::CommandList& list, const std::shared_ptr<const render::Frame>& frame, const renderer::Options& options,
                         std::uint32_t width, std::uint32_t height, renderer::Stats& stats);
    void submitted(gpu::Ticket ticket);
    std::vector<script::Arrival> take(bool wait);  // Of all that were submitted, or those the card is done with.

private:
    struct Open {
        script::GpuRequest request;
        std::shared_ptr<const render::Frame> frame;
        std::uint32_t width = 0, height = 0;
        renderer::Read read;           // Of a pick the depth.
        gpu::BufferHandle id{};        // Of a pick.
        gpu::Ticket ticket{};
        bool sent = false;
    };
    script::Arrival answer(const Open& open) const;
    script::Arrival picked(const Open& open) const;

    gpu::Device& device_;
    std::vector<script::GpuRequest> asked_;
    std::vector<Open> open_;
    gpu::TextureHandle ids_{};
    std::uint32_t idsWidth_ = 0, idsHeight_ = 0;
};
}
