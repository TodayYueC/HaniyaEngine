// G02: the haniya_gpu RHI on every usable adapter. Asynchronous submission on timelines, the upload
// ring and its races with drawing, deferred release of in-flight objects, double release, out of
// range uploads and copies, samplers and mipmapped textures through the bindless table, compute
// on the graphics and compute queues, lists recorded on four threads, frame times while
// streaming uploads, the pipeline cache, memory budgets and GPU timing. Validation must stay silent.
//   RhiTests [--require-validation]
#include "GpuSupport.hpp"
#include "../../Engine/Gpu/Dispatch.hpp"

#include <haniya/gpu/Shaders.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>

using namespace gputest;

namespace {
// Quads placed by push constants; no vertex buffers.
constexpr const char* quadSource = R"(struct Constants { float2 offset; float2 scale; float4 color; };
[[vk::push_constant]] ConstantBuffer<Constants> pc;
struct VertexOut { float4 position : SV_Position; float4 color : COLOR; };
static const float2 corners[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };
VertexOut vertexMain(uint id : SV_VertexID) {
    VertexOut o;
    o.position = float4(corners[id] * pc.scale + pc.offset, 0.5, 1.0);
    o.color = pc.color;
    return o;
}
float4 fragmentMain(VertexOut i) : SV_Target { return i.color; }
)";

// Instanced quads coloured by a per-instance vertex buffer (the buffer the race test rewrites).
constexpr const char* instanceSource = R"(struct VertexOut { float4 position : SV_Position; float4 color : COLOR; };
VertexOut vertexMain([[vk::location(0)]] float2 corner : CORNER, [[vk::location(1)]] float4 color : COLOR) {
    VertexOut o;
    o.position = float4(corner, 0.5, 1.0);
    o.color = color;
    return o;
}
float4 fragmentMain(VertexOut i) : SV_Target { return i.color; }
)";

// A full-screen triangle sampling a bindless texture with a bindless sampler at a chosen level.
constexpr const char* sampleSource = R"([[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(1, 0)]] SamplerState samplers[];
struct Constants { uint texture; uint sampler; float lod; float pad; };
[[vk::push_constant]] ConstantBuffer<Constants> pc;
struct VertexOut { float4 position : SV_Position; float2 uv : TEXCOORD; };
VertexOut vertexMain(uint id : SV_VertexID) {
    float2 uv = float2((id << 1) & 2, id & 2);
    VertexOut o;
    o.position = float4(uv * 2.0 - 1.0, 0.5, 1.0);
    o.uv = uv;
    return o;
}
float4 fragmentMain(VertexOut i) : SV_Target {
    return textures[NonUniformResourceIndex(pc.texture)].SampleLevel(samplers[NonUniformResourceIndex(pc.sampler)], i.uv, pc.lod);
}
)";

// Writes index * 3 + add into a bindless storage buffer.
constexpr const char* computeSource = R"([[vk::binding(2, 0)]] RWStructuredBuffer<uint> buffers[];
struct Constants { uint buffer; uint count; uint add; uint pad; };
[[vk::push_constant]] ConstantBuffer<Constants> pc;
[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID) {
    if (id.x < pc.count)
        buffers[NonUniformResourceIndex(pc.buffer)][id.x] = id.x * 3 + pc.add;
}
)";

// Columns of quads carrying an integer id, for R32Uint targets and indirect draws.
constexpr const char* idSource = R"(struct Constants { uint id; float depth; float pad0; float pad1; };
[[vk::push_constant]] ConstantBuffer<Constants> pc;
static const float2 corners[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };
struct VertexOut { float4 position : SV_Position; nointerpolation uint id : ID; };
VertexOut vertexMain(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    VertexOut o;
    float2 c = corners[vertex] * float2(0.25, 1.0) + float2(-0.75 + 0.5 * float(instance), 0.0);
    o.position = float4(c, pc.depth, 1.0);
    o.id = pc.id + instance;
    return o;
}
uint fragmentMain(VertexOut i) : SV_Target { return i.id; }
)";

struct IdConstants { std::uint32_t id; float depth, pad0, pad1; };
struct QuadConstants { float offset[2]; float scale[2]; float color[4]; };
struct SampleConstants { std::uint32_t texture, sampler; float lod, pad; };
struct ComputeConstants { std::uint32_t buffer, count, add, pad; };
struct Vertex2 { float x, y; };
struct Colour { float r, g, b, a; };

struct Shaders {
    CompiledShader quad, instance, sample, compute, id;
};

GraphicsPipelineDesc graphicsDesc(const CompiledShader& s, Format target, std::uint32_t constants, const char* label) {
    GraphicsPipelineDesc d;
    d.vertex = {s.entries[0].spirv, s.entries[0].name};
    d.fragment = {s.entries[1].spirv, s.entries[1].name};
    d.colors = {target};
    d.cull = Cull::None;
    d.pushConstantBytes = constants;
    d.label = label;
    return d;
}

double percentile(std::vector<double> v, double p) {
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, static_cast<std::size_t>(p * static_cast<double>(v.size() - 1) + 0.5))];
}

QuadConstants cell(std::uint32_t i, std::uint32_t grid) {
    // Overlapping cells: later draws cover part of earlier ones, so order matters.
    float size = 2.0f / static_cast<float>(grid);
    std::uint32_t x = i % grid, y = i / grid;
    QuadConstants c{};
    c.offset[0] = -1.0f + (static_cast<float>(x) + 0.5f) * size;
    c.offset[1] = -1.0f + (static_cast<float>(y) + 0.5f) * size;
    c.scale[0] = c.scale[1] = size * 0.8f;
    std::uint32_t h = i * 2654435761u;
    c.color[0] = static_cast<float>(h & 255) / 255.0f;
    c.color[1] = static_cast<float>((h >> 8) & 255) / 255.0f;
    c.color[2] = static_cast<float>((h >> 16) & 255) / 255.0f;
    c.color[3] = 1.0f;
    return c;
}

void recordCells(CommandList& list, TextureHandle target, PipelineHandle pipeline, std::uint32_t first, std::uint32_t count,
                 std::uint32_t grid, bool clear) {
    list.beginPass({{{target, clear ? std::optional(std::array<float, 4>{0, 0, 0, 1}) : std::nullopt}}, std::nullopt});
    list.setPipeline(pipeline);
    for (std::uint32_t i = first; i < first + count; ++i) {
        auto c = cell(i, grid);
        list.pushConstants(bytes(c));
        list.draw(6);
    }
    list.endPass();
}

void timelines(Device& device, const Shaders& shaders) {
    auto target = value(device.createTexture({32, 32, Format::RGBA8Unorm, RenderTarget | CopySource, "timeline"}));
    auto pipeline = value(device.createPipeline(graphicsDesc(shaders.quad, Format::RGBA8Unorm, sizeof(QuadConstants), "quad")));
    std::vector<Ticket> tickets;
    for (int i = 0; i < 8; ++i) {
        auto list = device.commands();
        recordCells(list, target, pipeline, 0, 4, 2, i == 0);
        tickets.push_back(ok(device.submit(std::move(list))));
    }
    for (std::size_t i = 1; i < tickets.size(); ++i)
        CHECK(tickets[i].queue == Queue::Graphics && tickets[i].value == tickets[i - 1].value + 1);
    ok(device.wait(tickets.back()));
    for (auto t : tickets)
        CHECK(device.done(t));  // a later point implies the earlier ones
    CHECK(codeOf(device.wait(Ticket{Queue::Graphics, tickets.back().value + 100})) == ErrorCode::InvalidValue);
    CHECK(!device.done(Ticket{Queue::Graphics, tickets.back().value + 100}));
    ok(device.waitIdle());
    ok(device.destroy(pipeline));
    ok(device.destroy(target));
}

void textureReadback(Device& device, const Shaders& shaders) {
    constexpr std::uint32_t width = 12, height = 5, size = width * height * 4;
    auto color = value(device.createTexture({width, height, Format::RGBA8Unorm, CopyDestination | CopySource, "read color", 2}));
    auto ids = value(device.createTexture({width, height, Format::R32Uint, RenderTarget | CopySource, "read ids"}));
    auto depth = value(device.createTexture({width, height, Format::D32Float, DepthTarget | CopySource, "read depth"}));
    auto desc = graphicsDesc(shaders.id, Format::R32Uint, sizeof(IdConstants), "read ids");
    desc.depth = Format::D32Float;
    auto pipeline = value(device.createPipeline(desc));
    auto output = [&] { return value(device.createBuffer({size, TransferDestination, Memory::Readback, "snapshot"})); };
    struct Snapshot {
        BufferHandle color, ids, depth;
        Ticket ticket;
    };
    std::array<Snapshot, 4> frames{};
    // Reuse the images without waiting. Only the destination buffers are per-frame.
    for (std::uint32_t i = 0; i < frames.size(); ++i) {
        auto& frame = frames[i];
        frame = {output(), output(), output(), {}};
        std::vector<std::uint8_t> pixels(size);
        for (std::uint32_t j = 0; j < size; ++j)
            pixels[j] = static_cast<std::uint8_t>(i + j);
        value(device.upload(color, bytes(pixels)));
        auto list = device.commands();
        list.beginPass({{{ids, std::array<float, 4>{}}}, DepthAttachment{depth, 1.0f}});
        list.setPipeline(pipeline);
        list.pushConstants(bytes(IdConstants{100 + 4 * i, 0.125f * static_cast<float>(i + 1), 0, 0}));
        list.draw(6, 3);
        list.endPass();
        list.copyTextureToBuffer(color, frame.color);
        list.copyTextureToBuffer(ids, frame.ids);
        list.copyTextureToBuffer(depth, frame.depth);
        frame.ticket = ok(device.submit(std::move(list)));
    }
    ok(device.destroy(pipeline));
    ok(device.destroy(color));
    ok(device.wait(frames.back().ticket));
    for (std::uint32_t i = 0; i < frames.size(); ++i) {
        auto& frame = frames[i];
        CHECK(device.done(frame.ticket));
        auto rgba = value(device.read(frame.color));
        auto picks = value(device.read(frame.ids));
        auto z = value(device.read(frame.depth));
        for (std::uint32_t j = 0; j < size; ++j)
            CHECK(rgba[j] == static_cast<std::byte>(i + j));
        for (std::uint32_t j = 0; j < width * height; ++j) {
            const auto column = (j % width) / (width / 4);
            std::uint32_t id;
            float sample;
            std::memcpy(&id, picks.data() + j * 4, 4);
            std::memcpy(&sample, z.data() + j * 4, 4);
            CHECK(id == (column == 3 ? 0 : 100 + 4 * i + column));
            CHECK(sample == (column == 3 ? 1.0f : 0.125f * static_cast<float>(i + 1)));
        }
        ok(device.destroy(frame.color));
        ok(device.destroy(frame.ids));
        ok(device.destroy(frame.depth));
    }

    auto out = output();
    auto small = value(device.createBuffer({size - 1, TransferDestination, Memory::Readback, "short"}));
    auto local = value(device.createBuffer({size, TransferDestination, Memory::Device, "not mapped"}));
    auto wrong = value(device.createBuffer({size, TransferSource, Memory::Readback, "wrong usage"}));
    auto target = value(device.createTexture({width, height, Format::RGBA8Unorm, RenderTarget, "no copy"}));
    auto hdr = value(device.createTexture({width, height, Format::RGBA16Float, CopySource, "eight bytes"}));
    auto rejected = [&](TextureHandle src, BufferHandle dst, Queue queue = Queue::Graphics) {
        auto list = device.commands(queue);
        list.copyTextureToBuffer(src, dst);
        return codeOf(device.submit(std::move(list)));
    };
    CHECK(rejected(depth, small) == ErrorCode::OutOfRange);
    CHECK(rejected(ids, local) == ErrorCode::InvalidValue);
    CHECK(rejected(ids, wrong) == ErrorCode::InvalidValue);
    CHECK(rejected(target, out) == ErrorCode::InvalidValue);
    CHECK(rejected(hdr, out) == ErrorCode::OutOfRange);
    for (const TextureRegion outside : {TextureRegion{1}, TextureRegion{0, 1}, TextureRegion{0, 0, width}, TextureRegion{0, 0, 1, 0, width}, TextureRegion{0, 0, 0, 1, 0, height}}) {
        auto list = device.commands();
        list.copyTextureToBuffer(ids, out, outside);
        CHECK(codeOf(device.submit(std::move(list))) == ErrorCode::OutOfRange);
    }
    CHECK(rejected(depth, out, Queue::Transfer) == ErrorCode::InvalidValue);
    CHECK(rejected(ids, out, Queue::Compute) == ErrorCode::InvalidValue);
    auto inside = device.commands();
    inside.beginPass({{}, DepthAttachment{depth, 1.0f}});
    inside.copyTextureToBuffer(ids, out);
    CHECK(codeOf(device.submit(std::move(inside))) == ErrorCode::InvalidValue);
    auto staleSource = device.commands();
    staleSource.copyTextureToBuffer(ids, out);
    ok(device.destroy(ids));
    CHECK(codeOf(device.submit(std::move(staleSource))) == ErrorCode::StaleHandle);
    CHECK(rejected(ids, out) == ErrorCode::StaleHandle);
    auto staleDestination = device.commands();
    staleDestination.copyTextureToBuffer(depth, out);
    ok(device.destroy(out));
    CHECK(codeOf(device.submit(std::move(staleDestination))) == ErrorCode::StaleHandle);
    CHECK(rejected(depth, out) == ErrorCode::StaleHandle);
    ok(device.destroy(depth));
    ok(device.destroy(target));
    ok(device.destroy(hdr));
    ok(device.destroy(small));
    ok(device.destroy(local));
    ok(device.destroy(wrong));
}

// Eight frames rewrite the same device-local instance buffer through the upload ring between
// draws, without waiting in between. Every frame must see exactly its own colour.
void uploadRace(Device& device, const Shaders& shaders) {
    std::vector<Vertex2> corners{{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    auto cornerBuffer = value(device.createBuffer({corners.size() * sizeof(Vertex2), Vertex, Memory::Device, "corners"}, bytes(corners)));
    auto colours = value(device.createBuffer({sizeof(Colour), Vertex, Memory::Device, "colour"}));
    auto desc = graphicsDesc(shaders.instance, Format::RGBA8Unorm, 0, "instanced");
    desc.bindings = {{0, sizeof(Vertex2), false}, {1, sizeof(Colour), true}};
    desc.attributes = {{0, 0, VertexFormat::Float2, 0}, {1, 1, VertexFormat::Float4, 0}};
    auto pipeline = value(device.createPipeline(desc));
    constexpr int frames = 8;
    std::vector<TextureHandle> targets;
    std::vector<Ticket> uploads;
    for (int f = 0; f < frames; ++f) {
        targets.push_back(value(device.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget | CopySource, "race"})));
        Colour c{static_cast<float>(f) / 7.0f, 1.0f - static_cast<float>(f) / 7.0f, f % 2 ? 1.0f : 0.0f, 1.0f};
        uploads.push_back(value(device.upload(colours, bytes(c))));
        auto list = device.commands();
        list.beginPass({{{targets.back(), std::array<float, 4>{0, 0, 0, 0}}}, std::nullopt});
        list.setPipeline(pipeline);
        list.setVertexBuffer(0, cornerBuffer);
        list.setVertexBuffer(1, colours);
        list.draw(6);
        list.endPass();
        ok(device.submit(std::move(list)));
    }
    for (int f = 0; f < frames; ++f) {
        auto image = value(device.read(targets[f]));
        std::array<std::uint8_t, 4> want{static_cast<std::uint8_t>(f * 255 / 7 + 0.5), static_cast<std::uint8_t>(255 - f * 255 / 7 + 0.5),
                                         static_cast<std::uint8_t>(f % 2 ? 255 : 0), 255};
        if (!near(pixel(image, 16, 8, 8), want, 3))
            throw std::runtime_error("frame " + std::to_string(f) + " saw another frame's upload");
        CHECK(device.done(uploads[f]));
    }
    std::cout << "  upload race: " << frames << " frames each saw their own upload\n";

    // Out of range uploads and copies are refused without touching the buffer.
    CHECK(codeOf(device.upload(colours, bytes(corners))) == ErrorCode::OutOfRange);
    CHECK(codeOf(device.upload(colours, bytes(Colour{}), 4)) == ErrorCode::OutOfRange);
    auto host = value(device.createBuffer({64, Vertex, Memory::Upload, "host"}));
    CHECK(codeOf(device.upload(host, bytes(Colour{}))) == ErrorCode::InvalidValue);  // written directly instead
    {
        auto list = device.commands();
        list.copyBuffer(cornerBuffer, 40, colours, 0, 16);  // the source has 48 bytes; corners lack TransferSource
        CHECK(codeOf(device.submit(std::move(list))) == ErrorCode::InvalidValue);
    }
    auto staging = value(device.createBuffer({64, TransferSource, Memory::Upload, "staging"}));
    {
        auto list = device.commands();
        list.copyBuffer(staging, 56, colours, 0, 16);
        CHECK(codeOf(device.submit(std::move(list))) == ErrorCode::OutOfRange);
    }
    {
        auto list = device.commands();
        list.copyBuffer(staging, 0, staging, 8, 16);
        CHECK(codeOf(device.submit(std::move(list))) == ErrorCode::InvalidValue);  // overlap
    }
    for (auto t : targets)
        ok(device.destroy(t));
    for (auto b : {cornerBuffer, colours, host, staging})
        ok(device.destroy(b));
    ok(device.destroy(pipeline));
}

void releases(Device& device, const Shaders& shaders) {
    auto target = value(device.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget | CopySource, "release"}));
    auto pipeline = value(device.createPipeline(graphicsDesc(shaders.quad, Format::RGBA8Unorm, sizeof(QuadConstants), "quad")));
    ok(device.waitIdle());
    auto base = device.stats();
    CHECK(base.pendingReleases == 0);

    // Destroyed while the GPU still uses it: the handle dies at once, the object stays until done.
    for (int i = 0; i < 3; ++i) {
        auto list = device.commands();
        recordCells(list, target, pipeline, 0, 1, 1, true);
        ok(device.submit(std::move(list)));
    }
    auto list = device.commands();
    recordCells(list, target, pipeline, 0, 1, 1, true);
    auto last = ok(device.submit(std::move(list)));
    ok(device.destroy(pipeline));
    CHECK(codeOf(device.destroy(pipeline)) == ErrorCode::StaleHandle);  // double release
    bool deferred = device.stats().pendingReleases == 1 || device.done(last);
    CHECK(deferred);
    ok(device.wait(last));
    CHECK(device.stats().pendingReleases == 0);
    auto image = value(device.read(target));
    CHECK(near(pixel(image, 16, 8, 8), {cell(0, 1).color[0] > 0 ? std::uint8_t(cell(0, 1).color[0] * 255 + 0.5f) : std::uint8_t(0),
                                         std::uint8_t(cell(0, 1).color[1] * 255 + 0.5f), std::uint8_t(cell(0, 1).color[2] * 255 + 0.5f), 255}));

    // Destroyed while a list that uses it is still being recorded: submission refuses the list and
    // the object waits until that list is gone.
    auto buffer = value(device.createBuffer({64, Vertex, Memory::Device, "open"}));
    auto open = device.commands();
    open.use(buffer);
    ok(device.destroy(buffer));
    ok(device.waitIdle());
    CHECK(device.stats().pendingReleases == 1);
    CHECK(codeOf(device.submit(std::move(open))) == ErrorCode::StaleHandle);
    ok(device.waitIdle());
    CHECK(device.stats().pendingReleases == 0);

    // Double releases of every kind; a reused slot gets a new generation.
    auto sampler = value(device.createSampler({}));
    ok(device.destroy(sampler));
    CHECK(codeOf(device.destroy(sampler)) == ErrorCode::StaleHandle);
    ok(device.destroy(target));
    CHECK(codeOf(device.destroy(target)) == ErrorCode::StaleHandle);
    auto again = value(device.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget | CopySource, "again"}));
    CHECK(again.index == target.index && again.generation != target.generation);
    CHECK(codeOf(device.read(target)) == ErrorCode::StaleHandle);
    ok(device.destroy(again));
    ok(device.waitIdle());
    auto after = device.stats();
    CHECK(after.buffers == base.buffers && after.textures == base.textures - 1 && after.pipelines == base.pipelines - 1 &&
          after.pendingReleases == 0);
    std::cout << "  releases: in-flight, open-list and double releases handled\n";
}

void bindlessTextures(Device& device, const Shaders& shaders) {
    // Mip 0: a 4x4 red/green checker; mip 1: blue; mip 2: white.
    auto texture = value(device.createTexture({4, 4, Format::RGBA8Unorm, Sampled | CopyDestination, "checker", 3}));
    std::vector<std::uint8_t> mip0(4 * 4 * 4), mip1(2 * 2 * 4), mip2(4);
    for (std::uint32_t y = 0; y < 4; ++y)
        for (std::uint32_t x = 0; x < 4; ++x) {
            bool red = (x + y) % 2 == 0;
            auto* p = &mip0[(y * 4 + x) * 4];
            p[0] = red ? 255 : 0;
            p[1] = red ? 0 : 255;
            p[2] = 0;
            p[3] = 255;
        }
    for (std::size_t i = 0; i < mip1.size(); i += 4) { mip1[i] = 0; mip1[i + 1] = 0; mip1[i + 2] = 255; mip1[i + 3] = 255; }
    std::fill(mip2.begin(), mip2.end(), std::uint8_t(255));
    value(device.upload(texture, bytes(mip0), 0));
    value(device.upload(texture, bytes(mip1), 1));
    auto landed = value(device.upload(texture, bytes(mip2), 2));
    auto sampler = value(device.createSampler({Filter::Nearest, Filter::Nearest, AddressMode::Clamp, 1.0f, "nearest"}));
    auto target = value(device.createTexture({64, 64, Format::RGBA8Unorm, RenderTarget | CopySource, "sampled"}));
    auto pipeline = value(device.createPipeline(graphicsDesc(shaders.sample, Format::RGBA8Unorm, sizeof(SampleConstants), "sample")));
    std::uint32_t textureSlot = value(device.bindless(texture)), samplerSlot = value(device.bindless(sampler));
    CHECK(textureSlot < device.bindlessLimits().textures && samplerSlot < device.bindlessLimits().samplers);

    for (float lod : {0.0f, 1.0f, 2.0f}) {
        auto list = device.commands();
        list.use(texture);
        list.use(sampler);
        list.beginPass({{{target, std::array<float, 4>{0, 0, 0, 0}}}, std::nullopt});
        list.setPipeline(pipeline);
        SampleConstants c{textureSlot, samplerSlot, lod, 0};
        list.pushConstants(bytes(c));
        list.draw(3);
        list.endPass();
        ok(device.submit(std::move(list)));
        auto image = value(device.read(target));
        for (std::uint32_t y = 0; y < 64; y += 9)
            for (std::uint32_t x = 0; x < 64; x += 9) {
                // The flipped viewport puts uv.y = 0 at the bottom of the image.
                std::uint32_t tx = x / 16, ty = (63 - y) / 16;
                std::array<std::uint8_t, 4> want = lod == 0.0f ? ((tx + ty) % 2 == 0 ? std::array<std::uint8_t, 4>{255, 0, 0, 255}
                                                                                     : std::array<std::uint8_t, 4>{0, 255, 0, 255})
                                                 : lod == 1.0f ? std::array<std::uint8_t, 4>{0, 0, 255, 255}
                                                               : std::array<std::uint8_t, 4>{255, 255, 255, 255};
                if (!near(pixel(image, 64, x, y), want))
                    throw std::runtime_error("sampled texel at " + std::to_string(x) + "," + std::to_string(y) + " lod " + std::to_string(lod) + " is wrong");
            }
    }
    CHECK(device.done(landed));

    auto atlas = value(device.createTexture({4, 4, Format::RGBA8Unorm, Sampled | CopyDestination | CopySource, "patch"}));
    value(device.upload(atlas, bytes(mip0)));
    const auto uploaded = device.stats().uploadedBytes;
    CHECK(codeOf(device.uploadRegion(atlas, UINT32_MAX, 0, 2, 2, bytes(mip1))) == ErrorCode::OutOfRange);
    CHECK(codeOf(device.uploadRegion(atlas, 1, 1, 2, 2, bytes(mip2))) == ErrorCode::OutOfRange);
    value(device.uploadRegion(atlas, 1, 1, 2, 2, bytes(mip1)));
    CHECK(device.stats().uploadedBytes - uploaded == mip1.size());
    const auto patched = value(device.read(atlas));
    auto expected = mip0;
    for (unsigned y : {1u, 2u})
        std::copy_n(mip1.begin(), 8, expected.begin() + (y * 4 + 1) * 4);
    CHECK(patched == expected);
    ok(device.destroy(atlas));

    // Failures: wrong sizes, levels, usage, and slots of objects without them.
    CHECK(codeOf(device.upload(texture, bytes(mip1), 0)) == ErrorCode::OutOfRange);
    CHECK(codeOf(device.upload(texture, bytes(mip2), 3)) == ErrorCode::OutOfRange);
    CHECK(codeOf(device.upload(target, bytes(mip0))) == ErrorCode::InvalidValue);  // no CopyDestination
    CHECK(codeOf(device.bindless(target)) == ErrorCode::InvalidValue);             // not Sampled
    CHECK(codeOf(device.createTexture({4, 4, Format::RGBA8Unorm, Sampled, "deep", 4})) == ErrorCode::OutOfRange);
    ok(device.destroy(value(device.createTexture({64, 64, Format::RGBA8Unorm, RenderTarget, "mipped", 2}))));
    TextureDesc several{64, 64, Format::RGBA8Unorm, RenderTarget, "mipped samples", 2};
    several.samples = 4;
    CHECK(codeOf(device.createTexture(several)) == ErrorCode::InvalidValue);
    CHECK(codeOf(device.createSampler({Filter::Linear, Filter::Linear, AddressMode::Repeat, 0.5f, "bad"})) == ErrorCode::OutOfRange);
    {
        auto list = device.commands();
        list.beginPass({{{target, std::array<float, 4>{0, 0, 0, 0}}}, std::nullopt});
        list.use(texture);  // inside a pass
        CHECK(codeOf(device.submit(std::move(list))) == ErrorCode::InvalidValue);
    }
    // Slots are recycled only after release: an open list still names the texture.
    std::optional<CommandList> holder(device.commands());
    holder->use(texture);
    ok(device.destroy(texture));
    auto replacement = value(device.createTexture({4, 4, Format::RGBA8Unorm, Sampled | CopyDestination, "replacement"}));
    holder.reset();
    ok(device.waitIdle());
    auto reused = value(device.createTexture({4, 4, Format::RGBA8Unorm, Sampled | CopyDestination, "reused"}));
    CHECK(value(device.bindless(replacement)) != textureSlot && value(device.bindless(reused)) == textureSlot);
    for (auto t : {replacement, reused, target})
        ok(device.destroy(t));
    ok(device.destroy(sampler));
    ok(device.destroy(pipeline));
    std::cout << "  bindless: 3 mip levels sampled through slots " << textureSlot << "/" << samplerSlot << "\n";
}

void dispatchBoundaries() {
    using haniya::gpu::detail::validateDispatch;
    constexpr std::array<std::uint32_t, 3> limits{65535, 65536, UINT32_MAX - 1};
    ok(validateDispatch(limits, limits[0], limits[1], limits[2]));
    CHECK(codeOf(validateDispatch(limits, limits[0] + 1, 1, 1)) == ErrorCode::OutOfRange);
    CHECK(codeOf(validateDispatch(limits, 1, limits[1] + 1, 1)) == ErrorCode::OutOfRange);
    CHECK(codeOf(validateDispatch(limits, 1, 1, UINT32_MAX)) == ErrorCode::OutOfRange);
    ok(validateDispatch({UINT32_MAX, UINT32_MAX, UINT32_MAX}, UINT32_MAX, UINT32_MAX, UINT32_MAX));
}

void compute(Device& device, const Shaders& shaders) {
    ComputePipelineDesc desc;
    desc.compute = {shaders.compute.entries[0].spirv, shaders.compute.entries[0].name};
    desc.pushConstantBytes = sizeof(ComputeConstants);
    desc.label = "fill";
    auto pipeline = value(device.createPipeline(desc));
    constexpr std::uint32_t count = 1000;
    CHECK(codeOf(device.createBuffer({1ull << 32, Storage, Memory::Device, "oversized"})) == ErrorCode::OutOfRange);
    auto readable = value(device.createBuffer({count * 4, Storage, Memory::Readback, "readable"}));
    auto local = value(device.createBuffer({count * 4, Storage | TransferSource, Memory::Device, "local"}));
    auto out = value(device.createBuffer({count * 4, TransferDestination, Memory::Readback, "out"}));

    // On the graphics queue, straight into host-visible memory.
    {
        auto list = device.commands();
        list.use(readable);
        list.setPipeline(pipeline);
        ComputeConstants c{value(device.bindless(readable)), count, 7, 0};
        list.pushConstants(bytes(c));
        list.dispatch((count + 63) / 64);
        ok(device.submit(std::move(list)));
        auto data = value(device.read(readable));
        auto* words = reinterpret_cast<const std::uint32_t*>(data.data());
        for (std::uint32_t i = 0; i < count; ++i)
            CHECK(words[i] == i * 3 + 7);
    }
    // On the compute queue (a dedicated family when the adapter has one); the graphics list that
    // copies the result waits for it through the buffer's tracking, with no explicit wait.
    for (int round = 0; round < 3; ++round) {
        auto work = device.commands(Queue::Compute);
        work.use(local);
        work.setPipeline(pipeline);
        ComputeConstants c{value(device.bindless(local)), count, 100u + static_cast<std::uint32_t>(round), 0};
        work.pushConstants(bytes(c));
        work.dispatch((count + 63) / 64);
        auto computed = ok(device.submit(std::move(work)));
        CHECK(computed.queue == (device.adapter().dedicatedCompute ? Queue::Compute : Queue::Graphics));
        auto copy = device.commands();
        copy.copyBuffer(local, 0, out, 0, count * 4);
        ok(device.submit(std::move(copy)));
        auto data = value(device.read(out));
        auto* words = reinterpret_cast<const std::uint32_t*>(data.data());
        for (std::uint32_t i = 0; i < count; ++i)
            CHECK(words[i] == i * 3 + 100 + static_cast<std::uint32_t>(round));
    }
    // A transfer list copies on the transfer queue and is waited for explicitly.
    {
        auto staging = value(device.createBuffer({count * 4, TransferSource, Memory::Upload, "staging"}));
        std::vector<std::uint32_t> words(count, 42);
        ok(device.write(staging, bytes(words)));
        auto copy = device.commands(Queue::Transfer);
        copy.copyBuffer(staging, 0, out, 0, count * 4);
        auto copied = ok(device.submit(std::move(copy)));
        ok(device.wait(copied));
        auto data = value(device.read(out));
        CHECK(reinterpret_cast<const std::uint32_t*>(data.data())[count - 1] == 42);
        auto bad = device.commands(Queue::Transfer);
        bad.setPipeline(pipeline);
        CHECK(codeOf(device.submit(std::move(bad))) == ErrorCode::InvalidValue);
        ok(device.destroy(staging));
    }
    {
        const auto limits = device.dispatchLimits();
        std::cout << "  dispatch limits: " << limits[0] << "x" << limits[1] << "x" << limits[2] << "\n";
        for (std::size_t axis = 0; axis < limits.size(); ++axis) {
            std::array<std::uint32_t, 3> groups{1, 1, 1};
            if (limits[axis] == UINT32_MAX) {
                // No representable overflow on this axis. Check equality without recording a huge dispatch.
                groups[axis] = UINT32_MAX;
                ok(haniya::gpu::detail::validateDispatch(limits, groups[0], groups[1], groups[2]));
                continue;
            }
            groups[axis] = limits[axis] + 1;
            auto list = device.commands(Queue::Compute);
            list.setPipeline(pipeline);
            list.dispatch(groups[0], groups[1], groups[2]);
            // First error wins. If validation regresses, force InvalidValue before any GPU submission.
            list.endPass();
            CHECK(codeOf(device.submit(std::move(list))) == ErrorCode::OutOfRange);
        }
        auto graphics = device.commands(Queue::Compute);
        graphics.beginPass({{{TextureHandle{}, std::nullopt}}, std::nullopt});
        CHECK(codeOf(device.submit(std::move(graphics))) == ErrorCode::InvalidValue);
        std::vector<CommandList> mixed;
        mixed.push_back(device.commands(Queue::Graphics));
        mixed.push_back(device.commands(Queue::Compute));
        if (device.adapter().dedicatedCompute)
            CHECK(codeOf(device.submit(mixed)) == ErrorCode::InvalidValue);
    }
    for (auto b : {readable, local, out})
        ok(device.destroy(b));
    ok(device.destroy(pipeline));
    std::cout << "  compute: graphics and " << (device.adapter().dedicatedCompute ? "dedicated compute" : "shared") << " queue, "
              << (device.adapter().dedicatedTransfer ? "dedicated" : "shared") << " transfer queue\n";
}

// 4096 overlapping draws recorded by one thread into one list, then by four threads into four
// lists submitted together. The images must be identical.
void threadedRecording(Device& device, const Shaders& shaders) {
    constexpr std::uint32_t grid = 64, draws = grid * grid, threads = 4;
    auto pipeline = value(device.createPipeline(graphicsDesc(shaders.quad, Format::RGBA8Unorm, sizeof(QuadConstants), "cells")));
    auto single = value(device.createTexture({256, 256, Format::RGBA8Unorm, RenderTarget | CopySource, "single"}));
    auto parallel = value(device.createTexture({256, 256, Format::RGBA8Unorm, RenderTarget | CopySource, "parallel"}));
    {
        auto list = device.commands();
        recordCells(list, single, pipeline, 0, draws, grid, true);
        ok(device.submit(std::move(list)));
    }
    std::vector<CommandList> lists;
    for (std::uint32_t t = 0; t < threads; ++t)
        lists.push_back(device.commands());
    std::vector<std::thread> workers;
    for (std::uint32_t t = 0; t < threads; ++t)
        workers.emplace_back([&, t] { recordCells(lists[t], parallel, pipeline, t * draws / threads, draws / threads, grid, t == 0); });
    for (auto& w : workers)
        w.join();
    ok(device.submit(lists));
    auto a = value(device.read(single));
    auto b = value(device.read(parallel));
    CHECK(a == b);
    std::size_t lit = 0;
    for (std::size_t i = 0; i < a.size(); i += 4)
        lit += a[i] || a[i + 1] || a[i + 2];
    CHECK(lit > a.size() / 8);
    ok(device.destroy(single));
    ok(device.destroy(parallel));
    ok(device.destroy(pipeline));
    std::cout << "  threads: " << threads << " lists recorded in parallel match one list (" << draws << " draws)\n";
}

std::uint32_t idAt(const std::vector<std::uint8_t>& image, std::uint32_t width, std::uint32_t x, std::uint32_t y) {
    std::uint32_t v;
    std::memcpy(&v, &image[(std::size_t{y} * width + x) * 4], 4);
    return v;
}

// Integer targets, viewports, front faces, blend modes and indirect draws (used by the G03 renderer).
void drawState(Device& device, const Shaders& shaders) {
    auto ids = value(device.createTexture({32, 32, Format::R32Uint, RenderTarget | CopySource, "ids"}));
    auto idDesc = graphicsDesc(shaders.id, Format::R32Uint, sizeof(IdConstants), "ids");
    auto idPipeline = value(device.createPipeline(idDesc));
    auto clearIds = [&](CommandList& list) {
        list.beginPass({{{ids, std::array<float, 4>{0, 0, 0, 0}}}, std::nullopt});
        list.setPipeline(idPipeline);
    };
    // Direct instanced draw: columns 0..2 carry ids 7, 8, 9; column 3 stays 0.
    {
        auto list = device.commands();
        clearIds(list);
        list.pushConstants(bytes(IdConstants{7, 0.5f, 0, 0}));
        list.draw(6, 3);
        list.endPass();
        ok(device.submit(std::move(list)));
        auto image = value(device.read(ids));
        CHECK(idAt(image, 32, 4, 16) == 7 && idAt(image, 32, 12, 16) == 8 && idAt(image, 32, 20, 16) == 9 && idAt(image, 32, 28, 16) == 0);
    }
    // Indirect: two records, the second with three instances.
    struct DrawArgs { std::uint32_t vertices, instances, firstVertex, firstInstance; };
    struct IndexedArgs { std::uint32_t indices, instances, firstIndex; std::int32_t vertexOffset; std::uint32_t firstInstance; };
    std::vector<DrawArgs> draws{{6, 1, 0, 0}, {6, 3, 0, 0}};
    auto args = value(device.createBuffer({sizeof(DrawArgs) * 2, Indirect, Memory::Device, "args"}, bytes(draws)));
    {
        auto list = device.commands();
        clearIds(list);
        list.pushConstants(bytes(IdConstants{20, 0.5f, 0, 0}));
        list.drawIndirect(args, 0, 2, sizeof(DrawArgs));
        list.endPass();
        ok(device.submit(std::move(list)));
        auto image = value(device.read(ids));
        CHECK(idAt(image, 32, 4, 16) == 20 && idAt(image, 32, 12, 16) == 21 && idAt(image, 32, 20, 16) == 22 && idAt(image, 32, 28, 16) == 0);
    }
    // Indexed indirect with a GPU-side count of 1 out of 2 records: the second (4 instances) never runs.
    std::vector<std::uint32_t> indices{0, 1, 2, 3, 4, 5};
    auto indexBuffer = value(device.createBuffer({indices.size() * 4, Index, Memory::Device, "indices"}, bytes(indices)));
    std::vector<IndexedArgs> indexed{{6, 2, 0, 0, 0}, {6, 4, 0, 0, 0}};
    auto indexedArgs = value(device.createBuffer({sizeof(IndexedArgs) * 2, Indirect, Memory::Device, "indexed"}, bytes(indexed)));
    auto countBuffer = value(device.createBuffer({4, Indirect, Memory::Device, "count"}, bytes(std::uint32_t{1})));
    if (device.adapter().drawIndirectCount) {
        auto list = device.commands();
        clearIds(list);
        list.setIndexBuffer(indexBuffer);
        list.pushConstants(bytes(IdConstants{40, 0.5f, 0, 0}));
        list.drawIndexedIndirectCount(indexedArgs, 0, countBuffer, 0, 2, sizeof(IndexedArgs));
        list.endPass();
        ok(device.submit(std::move(list)));
        auto image = value(device.read(ids));
        CHECK(idAt(image, 32, 4, 16) == 40 && idAt(image, 32, 12, 16) == 41 && idAt(image, 32, 20, 16) == 0 && idAt(image, 32, 28, 16) == 0);
    }
    // Indirect failures.
    {
        auto list = device.commands();
        clearIds(list);
        list.drawIndirect(indexBuffer, 0, 1);  // no Indirect usage
        CHECK(codeOf(device.submit(std::move(list))) == ErrorCode::InvalidValue);
        auto past = device.commands();
        clearIds(past);
        past.drawIndirect(args, 16, 2, sizeof(DrawArgs));  // the second record would end at 48 > 32
        CHECK(codeOf(device.submit(std::move(past))) == ErrorCode::OutOfRange);
        auto outside = device.commands();
        outside.drawIndirect(args, 0, 1);
        CHECK(codeOf(device.submit(std::move(outside))) == ErrorCode::InvalidValue);
    }

    // Viewports, front faces and additive blending on a colour target.
    auto colour = value(device.createTexture({32, 32, Format::RGBA8Unorm, RenderTarget | CopySource, "state"}));
    auto culled = graphicsDesc(shaders.quad, Format::RGBA8Unorm, sizeof(QuadConstants), "culled");
    culled.cull = Cull::Back;
    auto cullPipeline = value(device.createPipeline(culled));
    auto additive = graphicsDesc(shaders.quad, Format::RGBA8Unorm, sizeof(QuadConstants), "additive");
    additive.blend = Blend::Additive;
    auto addPipeline = value(device.createPipeline(additive));
    QuadConstants full{{0, 0}, {1, 1}, {0.25f, 0, 0, 1}};
    {
        auto list = device.commands();
        list.beginPass({{{colour, std::array<float, 4>{0, 0, 0, 1}}}, std::nullopt});
        list.setPipeline(cullPipeline);
        list.setViewport(0, 0, 16, 32);  // left half only
        list.pushConstants(bytes(full));
        list.draw(6);
        list.setViewport(16, 0, 16, 32);
        list.setFrontFace(true);  // the counter-clockwise quad is now a back face
        list.draw(6);
        list.setPipeline(addPipeline);
        list.setViewport(0, 0, 32, 16);  // top half, added twice
        list.pushConstants(bytes(full));
        list.draw(6);
        list.draw(6);
        list.endPass();
        ok(device.submit(std::move(list)));
        auto image = value(device.read(colour));
        CHECK(near(pixel(image, 32, 4, 24), {64, 0, 0, 255}));   // left, bottom: one draw
        CHECK(near(pixel(image, 32, 28, 24), {0, 0, 0, 255}));   // right, bottom: culled
        CHECK(near(pixel(image, 32, 4, 4), {191, 0, 0, 255}));   // left, top: 0.25 + 0.5
        CHECK(near(pixel(image, 32, 28, 4), {128, 0, 0, 255}));  // right, top: 0.5
    }
    {
        // A cleared rectangle replaces only its pixels; the description reports the creation values.
        auto list = device.commands();
        list.beginPass({{{colour, std::nullopt}}, std::nullopt});
        list.clearRect(std::array<float, 4>{0, 1, 0, 1}, std::nullopt, 24, 0, 8, 8);
        list.endPass();
        ok(device.submit(std::move(list)));
        auto image = value(device.read(colour));
        CHECK(near(pixel(image, 32, 28, 4), {0, 255, 0, 255}) && near(pixel(image, 32, 20, 4), {128, 0, 0, 255}));
        auto desc = value(device.describe(colour));
        CHECK(desc.width == 32 && desc.height == 32 && desc.format == Format::RGBA8Unorm && desc.label == "state");
        auto bad = device.commands();
        bad.beginPass({{{colour, std::nullopt}}, std::nullopt});
        bad.clearRect(std::nullopt, 1.0f, 0, 0, 4, 4);  // the pass has no depth target
        CHECK(codeOf(device.submit(std::move(bad))) == ErrorCode::InvalidValue);
        auto beyond = device.commands();
        beyond.beginPass({{{colour, std::nullopt}}, std::nullopt});
        beyond.clearRect(std::array<float, 4>{0, 0, 0, 0}, std::nullopt, 30, 0, 4, 4);
        CHECK(codeOf(device.submit(std::move(beyond))) == ErrorCode::OutOfRange);
    }
    {
        auto list = device.commands();
        list.setViewport(0, 0, 4, 4);  // outside a pass
        CHECK(codeOf(device.submit(std::move(list))) == ErrorCode::InvalidValue);
        auto empty = device.commands();
        empty.beginPass({{{colour, std::nullopt}}, std::nullopt});
        empty.setViewport(0, 0, 0, 4);
        CHECK(codeOf(device.submit(std::move(empty))) == ErrorCode::OutOfRange);
    }
    for (auto t : {ids, colour})
        ok(device.destroy(t));
    for (auto b : {args, indexBuffer, indexedArgs, countBuffer})
        ok(device.destroy(b));
    for (auto p : {idPipeline, cullPipeline, addPipeline})
        ok(device.destroy(p));
    std::cout << "  draw state: R32Uint ids, indirect" << (device.adapter().drawIndirectCount ? " and indirect-count" : "")
              << " draws, viewports, front faces, additive blending, cleared rectangles\n";
}

void submissionStates(Device& device) {
    const auto dropped = device.commands().submissionState();
    CHECK(dropped->load() == SubmissionState::Abandoned);

    auto target = device.commands();
    const auto replaced = target.submissionState();
    {
        auto source = device.commands();
        const auto state = source.submissionState();
        CHECK(state->load() == SubmissionState::Recording);
        auto moved = std::move(source);
        CHECK(!source.submissionState());
        CHECK(moved.submissionState() == state);
        target = std::move(moved);
        CHECK(replaced->load() == SubmissionState::Abandoned);
        CHECK(target.submissionState() == state);
    }
    const auto single = target.submissionState();
    CHECK(single->load() == SubmissionState::Recording);
    ok(device.submit(std::move(target)));
    CHECK(single->load() == SubmissionState::Submitted);

    CommandList batch[]{device.commands(), device.commands()};
    const auto first = batch[0].submissionState();
    const auto second = batch[1].submissionState();
    CHECK(first != second);
    ok(device.submit(batch));
    CHECK(first->load() == SubmissionState::Submitted);
    CHECK(second->load() == SubmissionState::Submitted);

    CommandList rejected[]{device.commands(), device.commands()};
    const auto valid = rejected[0].submissionState();
    const auto invalid = rejected[1].submissionState();
    rejected[1].endPass();
    CHECK(invalid->load() == SubmissionState::Recording);
    CHECK(codeOf(device.submit(rejected)) == ErrorCode::InvalidValue);
    CHECK(valid->load() == SubmissionState::Abandoned);
    CHECK(invalid->load() == SubmissionState::Abandoned);
    ok(device.waitIdle());
}

// Buffers handed to a list live until it is submitted (or dropped), then follow deferred release.
void listOwned(Device& device) {
    const auto before = device.stats().buffers;
    std::vector<std::uint32_t> data(64, 7);
    auto kept = value(device.createBuffer({256, Storage, Memory::Device, "owned"}, bytes(data)));
    {
        auto list = device.commands();
        list.use(kept);
        list.release(kept);
        CHECK(device.stats().buffers == before + 1);  // alive while the list is open
        auto ticket = ok(device.submit(std::move(list)));
        CHECK(codeOf(device.bindless(kept)) == ErrorCode::StaleHandle);  // dead at submission
        ok(device.wait(ticket));
    }
    auto dropped = value(device.createBuffer({256, Storage, Memory::Device, "dropped"}));
    {
        auto list = device.commands();
        list.release(dropped);
    }
    CHECK(codeOf(device.bindless(dropped)) == ErrorCode::StaleHandle);
    auto twice = value(device.createBuffer({256, Storage, Memory::Device, "twice"}));
    auto list = device.commands();
    list.release(twice);
    list.release(twice);
    const auto failed = list.submissionState();
    CHECK(codeOf(device.submit(std::move(list))) == ErrorCode::InvalidValue);
    CHECK(failed->load() == SubmissionState::Abandoned);
    CHECK(codeOf(device.bindless(twice)) == ErrorCode::StaleHandle);  // the failed list was dropped
    ok(device.waitIdle());
    CHECK(device.stats().buffers == before);
    std::cout << "  list-owned buffers: released at submission and when a list is dropped\n";
}

// Frames with two in flight, first without uploads, then streaming 4 MiB of texture data into a
// rotating set of textures every frame.
void uploadFrames(Instance& instance, std::uint32_t index, const Shaders& shaders) {
    DeviceOptions options;
    options.adapter = index;
    options.timing = true;
    auto device = value(instance.createDevice(options));
    constexpr std::uint32_t side = 1024, frames = 90;
    std::vector<TextureHandle> textures;
    for (int i = 0; i < 4; ++i)
        textures.push_back(value(device->createTexture({side, side, Format::RGBA8Unorm, Sampled | CopyDestination, "stream"})));
    std::vector<std::uint8_t> pixels(std::size_t{side} * side * 4);
    for (std::size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<std::uint8_t>(i * 7);
    for (auto t : textures)
        value(device->upload(t, bytes(pixels)));
    auto sampler = value(device->createSampler({}));
    auto target = value(device->createTexture({512, 512, Format::RGBA8Unorm, RenderTarget, "frame"}));
    auto pipeline = value(device->createPipeline(graphicsDesc(shaders.sample, Format::RGBA8Unorm, sizeof(SampleConstants), "sample")));
    std::uint32_t samplerSlot = value(device->bindless(sampler));
    auto run = [&](bool upload, std::vector<double>& cpu, std::vector<double>& gpu) {
        std::vector<Ticket> inFlight;
        for (std::uint32_t f = 0; f < frames; ++f) {
            auto start = std::chrono::steady_clock::now();
            auto texture = textures[f % textures.size()];
            if (upload) {
                pixels[f] = static_cast<std::uint8_t>(f);
                value(device->upload(texture, bytes(pixels)));
            }
            auto list = device->commands();
            list.use(texture);
            list.use(sampler);
            list.beginPass({{{target, std::array<float, 4>{0, 0, 0, 1}}}, std::nullopt});
            list.setPipeline(pipeline);
            SampleConstants c{value(device->bindless(texture)), samplerSlot, 0, 0};
            list.pushConstants(bytes(c));
            list.draw(3);
            list.endPass();
            inFlight.push_back(ok(device->submit(std::move(list))));
            if (inFlight.size() > 2) {
                ok(device->wait(inFlight.front()));
                gpu.push_back(value(device->gpuTime(inFlight.front())));
                inFlight.erase(inFlight.begin());
            }
            cpu.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
        ok(device->waitIdle());
    };
    std::vector<double> baseCpu, baseGpu, upCpu, upGpu;
    run(false, baseCpu, baseGpu);  // warm-up
    baseCpu.clear();
    baseGpu.clear();
    run(false, baseCpu, baseGpu);
    run(true, upCpu, upGpu);
    double baseMedian = percentile(baseCpu, 0.5), upMedian = percentile(upCpu, 0.5), upP95 = percentile(upCpu, 0.95);
    std::cout << "  upload frames: cpu median " << baseMedian << " ms -> " << upMedian << " ms, p95 " << percentile(baseCpu, 0.95) << " -> "
              << upP95 << " ms, max " << percentile(upCpu, 1.0) << " ms; gpu median " << percentile(baseGpu, 0.5) << " -> "
              << percentile(upGpu, 0.5) << " ms; " << (device->stats().uploadedBytes >> 20) << " MiB uploaded\n";
    // A spike is a frame far above the steady frame time with uploads running. The copy itself
    // costs time (4 MiB per frame through memcpy), so the comparison is against the upload median.
    CHECK(upP95 <= std::max(2.0 * upMedian, upMedian + 2.0));

    // Memory budgets: a 64 MiB device-local buffer shows up in some device-local heap.
    auto before = device->memory();
    auto big = value(device->createBuffer({64ull << 20, Storage, Memory::Device, "budget"}));
    auto heaps = device->memory();
    bool found = false;
    for (std::size_t i = 0; i < heaps.size(); ++i) {
        CHECK(heaps[i].size > 0 && heaps[i].budget > 0 && heaps[i].budget <= heaps[i].size);
        found |= heaps[i].deviceLocal && heaps[i].allocated >= before[i].allocated + (64ull << 20);
    }
    CHECK(found);
    ok(device->destroy(big));
    for (auto t : textures)
        ok(device->destroy(t));
}

void pipelineCache(Instance& instance, std::uint32_t index, const Shaders& shaders, std::vector<std::byte>& foreignOut,
                   const std::vector<std::byte>& foreignIn) {
    std::vector<std::byte> blob;
    {
        auto device = value(instance.createDevice(index));
        CHECK(!device->stats().pipelineCacheLoaded);
        value(device->createPipeline(graphicsDesc(shaders.quad, Format::RGBA8Unorm, sizeof(QuadConstants), "cached")));
        value(device->createPipeline(graphicsDesc(shaders.sample, Format::RGBA8Unorm, sizeof(SampleConstants), "cached")));
        blob = value(device->pipelineCache());
        CHECK(blob.size() > 64);
    }
    DeviceOptions options;
    options.adapter = index;
    options.pipelineCache = blob;
    {
        auto device = value(instance.createDevice(options));
        CHECK(device->stats().pipelineCacheLoaded);
        value(device->createPipeline(graphicsDesc(shaders.quad, Format::RGBA8Unorm, sizeof(QuadConstants), "cached")));
    }
    options.pipelineCache[options.pipelineCache.size() / 2] ^= std::byte{0x5A};  // damaged
    {
        auto device = value(instance.createDevice(options));
        CHECK(!device->stats().pipelineCacheLoaded);
        value(device->createPipeline(graphicsDesc(shaders.quad, Format::RGBA8Unorm, sizeof(QuadConstants), "uncached")));
    }
    if (!foreignIn.empty()) {  // from another adapter
        options.pipelineCache = foreignIn;
        auto device = value(instance.createDevice(options));
        CHECK(!device->stats().pipelineCacheLoaded);
    }
    foreignOut = blob;
    options.pipelineCache.clear();
    options.uploadRing = 1024;
    CHECK(codeOf(instance.createDevice(options)) == ErrorCode::OutOfRange);
    std::cout << "  pipeline cache: " << blob.size() << " bytes reused; damaged" << (foreignIn.empty() ? "" : " and foreign") << " data ignored\n";
}

// A small ring forces uploads larger than it to wrap and wait, and still land intact.
void smallRing(Instance& instance, std::uint32_t index) {
    DeviceOptions options;
    options.adapter = index;
    options.uploadRing = 1u << 20;
    auto device = value(instance.createDevice(options));
    std::vector<std::uint32_t> words(3u << 18);  // 3 MiB
    for (std::size_t i = 0; i < words.size(); ++i)
        words[i] = static_cast<std::uint32_t>(i * 2654435761u);
    auto local = value(device->createBuffer({words.size() * 4, TransferSource, Memory::Device, "big"}, bytes(words)));
    auto out = value(device->createBuffer({words.size() * 4, TransferDestination, Memory::Readback, "out"}));
    auto list = device->commands();
    list.copyBuffer(local, 0, out, 0, words.size() * 4);
    ok(device->submit(std::move(list)));
    auto data = value(device->read(out));
    CHECK(std::memcmp(data.data(), words.data(), data.size()) == 0);
    CHECK(device->stats().ringSize == (1u << 20) && device->stats().uploadedBytes == words.size() * 4);
    auto atlas = value(device->createTexture({512, 512, Format::RGBA8Unorm, Sampled | CopyDestination | CopySource, "patch limit"}));
    std::vector<std::uint8_t> image(512 * 512 * 4);
    value(device->upload(atlas, bytes(image)));
    std::vector<std::uint8_t> patch(512 * 256 * 4, 137);
    value(device->uploadRegion(atlas, 0, 128, 512, 256, bytes(patch)));
    std::copy(patch.begin(), patch.end(), image.begin() + 512 * 128 * 4);
    patch.resize(512 * 257 * 4);
    CHECK(codeOf(device->uploadRegion(atlas, 0, 0, 512, 257, bytes(patch))) == ErrorCode::Unsupported);
    CHECK(value(device->read(atlas)) == image);
    ok(device->destroy(atlas));
    std::cout << "  small ring: 3 MiB through a 1 MiB ring\n";
}

void timing(Instance& instance, std::uint32_t index, const Shaders& shaders) {
    DeviceOptions options;
    options.adapter = index;
    options.stageTiming = true;
    auto device = value(instance.createDevice(options));
    auto target = value(device->createTexture({512, 512, Format::RGBA8Unorm, RenderTarget, "timed"}));
    auto pipeline = value(device->createPipeline(graphicsDesc(shaders.quad, Format::RGBA8Unorm, sizeof(QuadConstants), "quad")));
    auto list = device->commands();
    list.timestamp("begin");
    recordCells(list, target, pipeline, 0, 1024, 32, true);
    list.timestamp("cells");
    auto t = ok(device->submit(std::move(list)));
    const auto samples = value(device->stageTimes(t));
    CHECK(samples.size() == 1 && samples[0].list == 0 && samples[0].name == "cells");
    CHECK(samples[0].milliseconds > 0);
    double ms = value(device->gpuTime(t));
    CHECK(ms > 0.0 && ms < 1000.0);
    auto plain = value(instance.createDevice(index));
    CHECK(codeOf(plain->gpuTime(t)) == ErrorCode::InvalidValue);
    CHECK(codeOf(plain->stageTimes(t)) == ErrorCode::InvalidValue);
    for (int pass = 0; pass < 3; ++pass) {
        std::array lists{device->commands(), device->commands()};
        for (auto& commands : lists) {
            commands.timestamp("begin");
            commands.barrier();
            commands.timestamp("barrier");
        }
        const auto stages = value(device->stageTimes(ok(device->submit(lists))));
        CHECK(stages.size() == 2 && stages[0].list == 0 && stages[1].list == 1);
        CHECK(stages[0].name == "barrier" && stages[1].name == "barrier");
    }
    CHECK(value(device->stageTimes(t))[0].name == "cells");
    for (int pass = 0; pass < 2; ++pass) {  // More markers than one query pool holds, and the pools used again.
        auto many = device->commands();
        for (int i = 0; i < 200; ++i) {
            many.barrier();
            many.timestamp("m" + std::to_string(i));
        }
        const auto stages = value(device->stageTimes(ok(device->submit(std::move(many)))));
        CHECK(stages.size() == 199 && stages.front().name == "m1" && stages.back().name == "m199");
        for (const auto& stage : stages) CHECK(stage.milliseconds >= 0 && stage.milliseconds < 1000);
    }
    std::cout << "  timing: 1024 draws took " << ms << " ms on the GPU\n";
}
}

int main(int argc, char** argv) try {
    dispatchBoundaries();
    bool requireValidation = argc > 1 && std::string(argv[1]) == "--require-validation";
    auto created = Instance::create(testInstance());
    if (auto* error = std::get_if<Error>(&created)) {
        if (error->code == ErrorCode::GpuUnavailable && !requireValidation) {
            std::cout << "SKIP: " << error->message << "\n";
            return 77;
        }
        (void)value(std::move(created));
    }
    auto instance = std::get<std::unique_ptr<Instance>>(std::move(created));
    if (requireValidation)
        CHECK(instance->validating());
    auto compiler = value(ShaderCompiler::create());
    Shaders shaders;
    shaders.quad = value(compiler->compile(quadSource, "quad.slang", {{"vertexMain", Stage::Vertex}, {"fragmentMain", Stage::Fragment}}));
    shaders.instance = value(compiler->compile(instanceSource, "instance.slang", {{"vertexMain", Stage::Vertex}, {"fragmentMain", Stage::Fragment}}));
    shaders.sample = value(compiler->compile(sampleSource, "sample.slang", {{"vertexMain", Stage::Vertex}, {"fragmentMain", Stage::Fragment}}));
    shaders.compute = value(compiler->compile(computeSource, "fill.slang", {{"computeMain", Stage::Compute}}));
    shaders.id = value(compiler->compile(idSource, "id.slang", {{"vertexMain", Stage::Vertex}, {"fragmentMain", Stage::Fragment}}));

    int tested = 0;
    std::vector<std::byte> foreign;
    for (auto& a : instance->adapters()) {
        if (!a.usable())
            continue;
        std::cout << "adapter " << a.index << ": " << a.name << " (transfer " << (a.dedicatedTransfer ? "dedicated" : "shared") << ", compute "
                  << (a.dedicatedCompute ? "dedicated" : "shared") << ")\n";
        {
            auto device = value(instance->createDevice(a.index));
            auto limits = device->bindlessLimits();
            std::cout << "  bindless table: " << limits.textures << " textures, " << limits.samplers << " samplers, " << limits.buffers << " buffers\n";
            timelines(*device, shaders);
            textureReadback(*device, shaders);
            uploadRace(*device, shaders);
            releases(*device, shaders);
            bindlessTextures(*device, shaders);
            compute(*device, shaders);
            threadedRecording(*device, shaders);
            drawState(*device, shaders);
            submissionStates(*device);
            listOwned(*device);
        }
        uploadFrames(*instance, a.index, shaders);
        std::vector<std::byte> mine;
        pipelineCache(*instance, a.index, shaders, mine, foreign);
        foreign = std::move(mine);
        smallRing(*instance, a.index);
        timing(*instance, a.index, shaders);
        ++tested;
    }
    if (tested == 0) {
        std::cout << "SKIP: no usable Vulkan 1.3 adapter\n";
        return 77;
    }
    requireClean(*instance);
    std::cout << "tested " << tested << " adapter(s)\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << "\n";
    return 1;
}
