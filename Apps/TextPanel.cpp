#include "TextPanel.hpp"
#include <haniya/content/Canvas.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace haniya {
namespace {
constexpr const char* source = R"(
[[vk::binding(0, 0)]] Texture2D textures[];
struct Constants { float4 rect; float2 origin; uint texture; uint pad; };
[[vk::push_constant]] ConstantBuffer<Constants> pc;
float4 vertexMain(uint id : SV_VertexID) : SV_Position {
    float2 corner = float2(id == 1 || id == 2 || id == 4 ? 1.0 : 0.0, id == 2 || id == 4 || id == 5 ? 1.0 : 0.0);
    return float4(lerp(pc.rect.xy, pc.rect.zw, corner), 0.0, 1.0);
}
float4 fragmentMain(float4 at : SV_Position) : SV_Target {
    return textures[NonUniformResourceIndex(pc.texture)].Load(int3(int2(at.xy - pc.origin), 0));
}
)";
struct Push { float rect[4]; float origin[2]; std::uint32_t texture, pad; };

template<class T> T require(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
}  // namespace

TextPanels::TextPanels(gpu::Device& device, gpu::ShaderCompiler& compiler, const std::filesystem::path& fonts)
    : device_(device), compiler_(compiler), library_(require(text::Library::create(256))) {
    font_ = require(library_->loadFile((fonts / "NotoSans-Regular.ttf").string()));
    if (auto error = library_->fallbacks(font_, {require(library_->loadFile((fonts / "NotoSansSC-Regular.otf").string()))}))
        throw std::runtime_error(error->message);
}

TextPanels::~TextPanels() {
    for (const auto& panel : panels_)
        if (panel.texture) (void)device_.destroy(panel.texture);
    for (const auto& [format, pipeline] : pipelines_) (void)device_.destroy(pipeline);
}

render::Result<gpu::PipelineHandle> TextPanels::pipelineFor(gpu::Format format) {
    for (const auto& [known, pipeline] : pipelines_)
        if (known == format) return pipeline;
    auto compiled = compiler_.compile(source, "text-panel.slang", {{"vertexMain", gpu::Stage::Vertex}, {"fragmentMain", gpu::Stage::Fragment}});
    if (auto* error = std::get_if<base::Error>(&compiled)) return *error;
    const auto& shader = std::get<gpu::CompiledShader>(compiled);
    gpu::GraphicsPipelineDesc desc;
    desc.vertex = {shader.entries[0].spirv, shader.entries[0].name};
    desc.fragment = {shader.entries[1].spirv, shader.entries[1].name};
    desc.colors = {format};
    desc.cull = gpu::Cull::None;
    desc.blend = gpu::Blend::Alpha;
    desc.pushConstantBytes = sizeof(Push);
    desc.label = "text panel";
    auto created = device_.createPipeline(desc);
    if (auto* error = std::get_if<base::Error>(&created)) return *error;
    return pipelines_.emplace_back(format, std::get<gpu::PipelineHandle>(created)).second;
}

render::Status TextPanels::paint(Panel& panel) {
    if (panel.texture)
        if (auto error = device_.destroy(panel.texture)) return error;
    panel.texture = {};
    if (panel.lines.empty()) return {};
    namespace canvas = content::canvas;
    const float size = 12 * panel.scale, gap = size * 1.35f, margin = size * .6f;
    struct Piece { canvas::Path path; std::array<float, 4> color; double y; };
    std::vector<Piece> pieces;
    double width = 0, y = margin;
    for (const auto& line : panel.lines) {
        const text::Span span{line.text};
        auto made = library_->outline(std::span(&span, 1), font_, {size, text::Align::Left, 1.35f, float(panel.limit) - 2 * margin});
        if (auto* error = std::get_if<base::Error>(&made)) return *error;
        const auto& outline = std::get<text::Outline>(made);
        for (const auto& part : outline.parts) {
            auto path = canvas::flatten(part.commands, 1);
            if (auto* error = std::get_if<base::Error>(&path)) return *error;
            pieces.push_back({std::get<canvas::Path>(std::move(path)), line.color, y + size});
        }
        width = std::max(width, double(outline.right));
        y += double(gap) * std::max(1u, outline.lines);
    }
    panel.width = std::min(panel.limit, std::uint32_t(std::ceil(width + 2 * margin)));
    panel.height = std::uint32_t(std::ceil(y + margin * .6));
    std::vector<std::uint8_t> pixels(std::size_t(panel.width) * panel.height * 4);
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i] = 12, pixels[i + 1] = 14, pixels[i + 2] = 18;
        pixels[i + 3] = 205;
    }
    const canvas::Surface surface{pixels, panel.width, panel.height, {}, 1};
    for (auto& piece : pieces) {
        for (auto& contour : piece.path)
            for (auto& p : contour.points) p = {p.x + margin, piece.y - p.y};
        canvas::Paint paint;
        paint.color = piece.color;
        canvas::fill(surface, piece.path, paint);
    }
    auto created = device_.createTexture({panel.width, panel.height, gpu::Format::RGBA8Unorm, gpu::Sampled | gpu::CopyDestination, "text panel"});
    if (auto* error = std::get_if<base::Error>(&created)) return *error;
    panel.texture = std::get<gpu::TextureHandle>(created);
    auto uploaded = device_.upload(panel.texture, std::as_bytes(std::span(pixels)));
    if (auto* error = std::get_if<base::Error>(&uploaded)) return *error;
    return {};
}

render::Status TextPanels::draw(gpu::CommandList& list, gpu::TextureHandle target, Corner corner, const std::vector<Line>& lines, float scale) {
    auto described = device_.describe(target);
    if (auto* error = std::get_if<base::Error>(&described)) return *error;
    const auto& desc = std::get<gpu::TextureDesc>(described);
    auto& panel = panels_[std::size_t(corner)];
    if (panel.lines != lines || panel.scale != scale || panel.limit != desc.width) {
        panel.lines = lines;
        panel.scale = scale;
        panel.limit = desc.width;
        if (auto error = paint(panel)) return error;
    }
    if (!panel.texture) return {};
    auto pipeline = pipelineFor(desc.format);
    if (auto* error = std::get_if<base::Error>(&pipeline)) return *error;
    auto slot = device_.bindless(panel.texture);
    if (auto* error = std::get_if<base::Error>(&slot)) return *error;
    const float w = float(desc.width), h = float(desc.height), top = corner == Corner::TopLeft ? 0 : std::max(0.f, h - float(panel.height));
    Push push{};
    // Clip space points up.
    push.rect[0] = -1;
    push.rect[1] = 1 - 2 * top / h;
    push.rect[2] = -1 + 2 * float(panel.width) / w;
    push.rect[3] = 1 - 2 * (top + float(panel.height)) / h;
    push.origin[1] = top;
    push.texture = std::get<std::uint32_t>(slot);
    gpu::RenderPass pass;
    pass.colors.push_back({target, std::nullopt});
    list.beginPass(pass);
    list.setPipeline(std::get<gpu::PipelineHandle>(pipeline));
    list.pushConstants(std::as_bytes(std::span(&push, 1)));
    list.draw(6);
    list.endPass();
    return {};
}
}  // namespace haniya
