#pragma once
// Draws what scripts ask of ctx.debug over a finished picture. Part of the development tools only: the player has neither
// this code nor its shader.
#include <haniya/gpu/Shaders.hpp>
#include <haniya/renderer/Renderer.hpp>
#include <haniya/script/Types.hpp>
#include <span>
#include <vector>

namespace haniya {
class DebugLines {
public:
    DebugLines(gpu::Device& device, gpu::ShaderCompiler& compiler) : device_(device), compiler_(compiler) {}
    ~DebugLines();
    DebugLines(const DebugLines&) = delete;
    DebugLines& operator=(const DebugLines&) = delete;

    // Lines drawn during step `tick` show until the next one begins, or for their own time.
    void add(std::span<const script::DebugLine> lines, std::uint64_t tick, std::uint32_t tickHz);
    void begin(std::uint64_t tick);
    void clear() { lines_.clear(); }
    bool visible = true;
    float thickness = 1.5f;  // In pixels of a picture 1080 high or less.

    // In the view of the frame's first camera. Records nothing without lines.
    render::Status draw(gpu::CommandList& list, gpu::TextureHandle target, const render::Frame& frame);

private:
    struct Line {
        script::DebugLine line;
        std::uint64_t until;
    };
    render::Result<gpu::PipelineHandle> pipelineFor(gpu::Format format);

    gpu::Device& device_;
    gpu::ShaderCompiler& compiler_;
    std::vector<Line> lines_;
    std::vector<std::pair<gpu::Format, gpu::PipelineHandle>> pipelines_;
};
}  // namespace haniya
