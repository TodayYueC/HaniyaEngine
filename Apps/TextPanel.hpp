#pragma once
// A box of text over a finished picture, for the preview. It has its own font atlas and pipeline, so it still shows when the
// game's do not work. Development tools only.
#include <haniya/gpu/Gpu.hpp>
#include <haniya/gpu/Shaders.hpp>
#include <haniya/render/Resources.hpp>
#include <haniya/text/Text.hpp>
#include <filesystem>

namespace haniya {
class TextPanels {
public:
    struct Line {
        std::string text;
        std::array<float, 4> color{.92f, .94f, .96f, 1};
        bool operator==(const Line&) const = default;
    };
    enum class Corner { TopLeft, BottomLeft };

    TextPanels(gpu::Device& device, gpu::ShaderCompiler& compiler, const std::filesystem::path& fonts);
    ~TextPanels();
    TextPanels(const TextPanels&) = delete;
    TextPanels& operator=(const TextPanels&) = delete;

    // Drawn anew only when something changed. Lines longer than the window are wrapped; no lines, no box.
    render::Status draw(gpu::CommandList& list, gpu::TextureHandle target, Corner corner, const std::vector<Line>& lines, float scale);

private:
    struct Panel {
        std::vector<Line> lines;
        float scale = 0;
        std::uint32_t limit = 0, width = 0, height = 0;
        gpu::TextureHandle texture;
    };
    render::Status paint(Panel& panel);
    render::Result<gpu::PipelineHandle> pipelineFor(gpu::Format format);

    gpu::Device& device_;
    gpu::ShaderCompiler& compiler_;
    std::unique_ptr<text::Library> library_;
    text::FontId font_;
    std::array<Panel, 2> panels_;
    std::vector<std::pair<gpu::Format, gpu::PipelineHandle>> pipelines_;
};
}  // namespace haniya
