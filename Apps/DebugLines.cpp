#include "DebugLines.hpp"
#include <algorithm>
#include <cstddef>

namespace haniya {
namespace {
constexpr const char* source = R"(
struct Constants { float4 row0, row1, row2, row3; float2 pixel; float width; float pad; };
[[vk::push_constant]] ConstantBuffer<Constants> pc;
struct VertexOut { float4 position : SV_Position; float4 color : COLOR; };
float4 onScreen(float3 p) { float4 w = float4(p, 1.0); return float4(dot(pc.row0, w), dot(pc.row1, w), dot(pc.row2, w), dot(pc.row3, w)); }
VertexOut vertexMain(uint id : SV_VertexID, [[vk::location(0)]] float3 from : FROM, [[vk::location(1)]] float3 to : TO,
                     [[vk::location(2)]] float4 color : COLOR) {
    float4 a = onScreen(from), b = onScreen(to);
    const float nearest = 1e-4;
    VertexOut o;
    o.color = color;
    if (a.w < nearest && b.w < nearest) { o.position = float4(2.0, 2.0, 0.0, 1.0); return o; }
    if (a.w < nearest) a = lerp(a, b, (nearest - a.w) / (b.w - a.w));
    if (b.w < nearest) b = lerp(b, a, (nearest - b.w) / (a.w - b.w));
    float2 pa = a.xy / a.w, pb = b.xy / b.w;
    float2 along = (pb - pa) / pc.pixel;
    along = dot(along, along) > 1e-12 ? normalize(along) : float2(1.0, 0.0);
    float2 side = float2(-along.y, along.x) * pc.width * 0.5 * pc.pixel;
    bool end = id == 2 || id == 4 || id == 5, right = id == 1 || id == 2 || id == 4;
    o.position = float4((end ? pb : pa) + (right ? side : -side), 0.0, 1.0);
    return o;
}
float4 fragmentMain(VertexOut i) : SV_Target { return i.color; }
)";
struct Push { float rows[4][4]; float pixel[2]; float width; float pad; };
struct Vertex { float from[3], to[3], color[4]; };
}  // namespace

DebugLines::~DebugLines() {
    for (const auto& [format, pipeline] : pipelines_) device_.destroy(pipeline);
}

void DebugLines::add(std::span<const script::DebugLine> lines, std::uint64_t tick, std::uint32_t tickHz) {
    for (const auto& line : lines) lines_.push_back({line, tick + std::uint64_t(std::max(line.seconds, 0.f) * float(tickHz))});
}

void DebugLines::begin(std::uint64_t tick) {
    std::erase_if(lines_, [&](const Line& l) { return l.until < tick; });
}

render::Result<gpu::PipelineHandle> DebugLines::pipelineFor(gpu::Format format) {
    for (const auto& [known, pipeline] : pipelines_)
        if (known == format) return pipeline;
    auto compiled = compiler_.compile(source, "debug-lines.slang", {{"vertexMain", gpu::Stage::Vertex}, {"fragmentMain", gpu::Stage::Fragment}});
    if (auto* error = std::get_if<base::Error>(&compiled)) return *error;
    const auto& shader = std::get<gpu::CompiledShader>(compiled);
    gpu::GraphicsPipelineDesc desc;
    desc.vertex = {shader.entries[0].spirv, shader.entries[0].name};
    desc.fragment = {shader.entries[1].spirv, shader.entries[1].name};
    desc.bindings = {{0, sizeof(Vertex), true}};
    desc.attributes = {{0, 0, gpu::VertexFormat::Float3, offsetof(Vertex, from)}, {1, 0, gpu::VertexFormat::Float3, offsetof(Vertex, to)},
                       {2, 0, gpu::VertexFormat::Float4, offsetof(Vertex, color)}};
    desc.colors = {format};
    desc.cull = gpu::Cull::None;
    desc.blend = gpu::Blend::Alpha;
    desc.pushConstantBytes = sizeof(Push);
    desc.label = "debug lines";
    auto created = device_.createPipeline(desc);
    if (auto* error = std::get_if<base::Error>(&created)) return *error;
    return pipelines_.emplace_back(format, std::get<gpu::PipelineHandle>(created)).second;
}

render::Status DebugLines::draw(gpu::CommandList& list, gpu::TextureHandle target, const render::Frame& frame) {
    if (!visible || lines_.empty() || frame.views.empty()) return {};
    auto described = device_.describe(target);
    if (auto* error = std::get_if<base::Error>(&described)) return *error;
    const auto& desc = std::get<gpu::TextureDesc>(described);
    auto pipeline = pipelineFor(desc.format);
    if (auto* error = std::get_if<base::Error>(&pipeline)) return *error;

    std::vector<Vertex> vertices;
    vertices.reserve(lines_.size());
    for (const auto& [l, until] : lines_)
        vertices.push_back({{l.from.x, l.from.y, l.from.z}, {l.to.x, l.to.y, l.to.z}, {l.color.r, l.color.g, l.color.b, l.color.a}});
    auto buffer = device_.createBuffer({vertices.size() * sizeof(Vertex), gpu::Vertex, gpu::Memory::Device, "debug lines"}, std::as_bytes(std::span(vertices)));
    if (auto* error = std::get_if<base::Error>(&buffer)) return *error;
    const auto handle = std::get<gpu::BufferHandle>(buffer);

    const auto& view = frame.views.front();
    const auto& part = view.lens.viewport;
    const float x = part[0] * float(desc.width), y = part[1] * float(desc.height), width = part[2] * float(desc.width), height = part[3] * float(desc.height);
    if (width < 1 || height < 1) return {};
    Push push{};
    renderer::viewRows(view, width / height, push.rows);
    push.pixel[0] = 2 / width;
    push.pixel[1] = 2 / height;
    push.width = thickness * std::max(1.f, float(desc.height) / 1080);
    gpu::RenderPass pass;
    pass.colors.push_back({target, std::nullopt});
    list.beginPass(pass);
    list.setViewport(x, y, width, height);
    list.setPipeline(std::get<gpu::PipelineHandle>(pipeline));
    list.setVertexBuffer(0, handle);
    list.pushConstants(std::as_bytes(std::span(&push, 1)));
    list.draw(6, std::uint32_t(vertices.size()));
    list.endPass();
    list.release(handle);
    return {};
}
}  // namespace haniya
