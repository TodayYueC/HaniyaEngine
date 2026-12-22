// M2-C3 mandatory GPU scenarios (dual-adapter VVL + sync validation):
// 1. Depth-based multi-pass outline; 2. Offscreen RT 3D monitor; 3. 100,000 GPGPU compute particles;
// 4. Negative pipeline validation.
#include "GpuSupport.hpp"
#include <haniya/render/Components.hpp>
#include <haniya/renderer/Renderer.hpp>

#include <cmath>
#include <cstring>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

void runPassCompositionTests(Device& device, rr::Materials& materials);

namespace {

r::MeshData makeQuad(float halfW, float halfH) {
    r::MeshData m;
    m.positions = {{-halfW, -halfH, 0}, {halfW, -halfH, 0}, {halfW, halfH, 0}, {-halfW, halfH, 0}};
    m.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    m.uvs = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

r::MeshInstance makeInst(r::MeshHandle mesh, r::MaterialHandle mat) {
    r::MeshInstance mi;
    mi.mesh = mesh;
    mi.materials[0] = mat;
    return mi;
}

std::vector<std::uint8_t> drawOne(Device& dev, rr::Renderer& renderer, r::DeviceCache& cache,
                                  r::World& w, r::Resources& res, std::uint32_t width, std::uint32_t height,
                                  rr::Options opt, std::uint64_t frameNum, rr::Stats* outStats = nullptr) {
    opt.resources = &res;
    auto frame = value(r::extract(w, res, frameNum));
    ok(cache.prepare(*frame));
    auto target = value(dev.createTexture({width, height, Format::RGBA8Unorm, RenderTarget | CopySource, "custom target"}));
    auto list = dev.commands();
    auto stats = value(renderer.draw(*frame, list, target, opt));
    if (outStats) *outStats = stats;
    ok(dev.submit(std::move(list)));
    ok(dev.waitIdle());
    auto rgba = value(dev.read(target));
    cache.complete(frameNum, res);
    dev.destroy(target);
    return rgba;
}

// 1. Depth-based multi-pass outline (Pass 1: sceneDepth -> named RT "edge"; Pass 2: composite edge + sceneColor -> sceneColor).
void testDepthOutline(Device& dev, rr::Materials& materials) {
    rr::ShaderSource edgeSh;
    edgeSh.name = "m2c_edge_detect";
    edgeSh.mode = rr::ShaderMode::Pass;
    edgeSh.code = R"(
float4 effect(float2 uv) {
    float2 t = texel();
    float c = linearizeDepth(sceneDepth(uv));
    float l = linearizeDepth(sceneDepth(uv - float2(t.x, 0.0)));
    float r = linearizeDepth(sceneDepth(uv + float2(t.x, 0.0)));
    float u0 = linearizeDepth(sceneDepth(uv - float2(0.0, t.y)));
    float d0 = linearizeDepth(sceneDepth(uv + float2(0.0, t.y)));
    float diff = max(max(abs(c - l), abs(c - r)), max(abs(c - u0), abs(c - d0)));
    float e = diff > 1.0 ? 1.0 : 0.0;
    return float4(e, 0.0, 0.0, 1.0);
}
)";
    ok(materials.compile(edgeSh));

    rr::ShaderSource compSh;
    compSh.name = "m2c_edge_comp";
    compSh.mode = rr::ShaderMode::Pass;
    compSh.textures = {"edgeTex"};
    compSh.code = R"(
float4 effect(float2 uv) {
    float e = sample_edgeTex(uv).r;
    float4 base = source(uv);
    return e > 0.5 ? float4(0.0, 1.0, 0.0, 1.0) : base;
}
)";
    ok(materials.compile(compSh));

    r::Resources res;
    auto tx = res.begin();
    auto quad = value(tx.mesh(makeQuad(0.6f, 0.6f), "box"));
    r::MaterialData white;
    white.baseColor = {1, 1, 1, 1};
    white.unlit = true;
    auto mat = value(tx.material(white, "white"));
    ok(tx.commit());

    r::World w;
    ok(r::install(w));
    auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 0, 3}, {}, {1, 1, 1}}));
    r::Lens lens;
    lens.nearPlane = 0.5f;
    lens.farPlane = 50.0f;
    ok(w.add(cam, lens));
    auto obj = value(w.create());
    ok(w.add(obj, makeInst(quad, mat)));

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);

    rr::Options opt;
    opt.clear = {0, 0, 0, 1};
    opt.pipeline.targets.push_back({"edge", 0, 0, 1.0f, r::PixelFormat::RGBA8,
                                    r::TextureUsage::RenderTarget | r::TextureUsage::Sampled});
    rr::RenderPassDesc p1;
    p1.name = "outline_edge";
    p1.slot = rr::PassSlot::BeforePost;
    p1.shader = "m2c_edge_detect";
    p1.outputTarget = "edge";
    p1.textures["depth"] = {"sceneDepth", {}, {}, {}};
    rr::RenderPassDesc p2;
    p2.name = "outline_comp";
    p2.slot = rr::PassSlot::BeforePost;
    p2.shader = "m2c_edge_comp";
    p2.after = {"outline_edge"};
    p2.textures["edgeTex"] = {"edge", {}, r::Filter::Nearest, r::Wrap::Clamp};
    p2.textures["sc"] = {"sceneColor", {}, {}, {}};
    opt.pipeline.passes = {p1, p2};

    const auto rgba = drawOne(dev, renderer, cache, w, res, 64, 64, opt, 1);
    CHECK(near(pixel(rgba, 64, 32, 32), {255, 255, 255, 255}));
    CHECK(near(pixel(rgba, 64, 2, 2), {0, 0, 0, 255}));
    int greenEdges = 0;
    for (std::uint32_t y = 0; y < 64; ++y)
        for (std::uint32_t x = 0; x < 64; ++x) {
            const auto p = pixel(rgba, 64, x, y);
            if (p[1] > 200 && p[0] < 60 && p[2] < 60) ++greenEdges;
        }
    CHECK(greenEdges >= 16);
}

// 2. Offscreen RT 3D monitor: offscreen Pass renders a red quad onto a persistent RenderTarget|Sampled texture
//    with blue clear; main scene 3D monitor quad samples that texture.
void testOffscreenMonitor(Device& dev, rr::Materials& materials) {
    r::Resources res;
    auto tx = res.begin();
    r::TextureData monTex;
    monTex.width = 64;
    monTex.height = 64;
    monTex.format = r::PixelFormat::RGBA8;
    monTex.usage = r::TextureUsage::RenderTarget | r::TextureUsage::Sampled;
    monTex.srgb = false;
    auto monH = value(tx.texture(monTex, "monitor_rt"));
    auto bigQuad = value(tx.mesh(makeQuad(1.2f, 1.2f), "monitor_quad"));
    auto smallQuad = value(tx.mesh(makeQuad(0.45f, 0.45f), "subject_quad"));

    r::MaterialData monMat;
    monMat.baseColor = {1, 1, 1, 1};
    monMat.baseTexture = monH;
    monMat.unlit = true;
    auto monMatH = value(tx.material(monMat, "mon_mat"));

    r::MaterialData redMat;
    redMat.baseColor = {1, 0, 0, 1};
    redMat.unlit = true;
    auto redMatH = value(tx.material(redMat, "red_mat"));
    ok(tx.commit());

    r::World w;
    ok(r::install(w));
    auto mainCam = value(w.create());
    ok(w.setTransform(mainCam, {{0, 0, 3}, {}, {1, 1, 1}}));
    r::Lens mainLens;
    mainLens.orthographic = true;
    mainLens.height = 3.0f;
    ok(w.add(mainCam, mainLens));

    auto monEnt = value(w.create());
    ok(w.add(monEnt, makeInst(bigQuad, monMatH)));

    auto subjEnt = value(w.create());
    ok(w.setTransform(subjEnt, {{0, 0, -20}, {}, {1, 1, 1}}));
    ok(w.add(subjEnt, makeInst(smallQuad, redMatH)));

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);

    rr::Options opt;
    opt.clear = {0, 0, 0, 1};
    rr::RenderPassDesc off;
    off.name = "monitor_pass";
    off.slot = rr::PassSlot::Offscreen;
    off.renderScene = true;
    off.renderSky = false;
    off.outputTexture = monH;
    off.clearColor = r::Color{0, 0, 1, 1};
    rr::PassCamera offCam;
    offCam.world.origin = {0, 0, -17};
    offCam.lens.orthographic = true;
    offCam.lens.height = 2.0f;
    off.camera = offCam;
    opt.pipeline.passes = {off};

    const auto rgba = drawOne(dev, renderer, cache, w, res, 64, 64, opt, 1);
    // Center of monitor displays the red subject quad.
    const auto center = pixel(rgba, 64, 32, 32);
    CHECK(center[0] > 200 && center[1] < 40 && center[2] < 40);
    // Border inside monitor quad (still on monitor, outside subject) displays the blue offscreen clear.
    const auto border = pixel(rgba, 64, 16, 32);
    CHECK(border[2] > 200 && border[0] < 40 && border[1] < 40);
    // Outside monitor quad displays main black clear.
    const auto outside = pixel(rgba, 64, 2, 2);
    CHECK(outside[0] < 20 && outside[1] < 20 && outside[2] < 20);
}

// 3. 100,000 GPGPU compute particles: ComputePass advances 100k particles in Storage buffer,
//    GraphicsPass renders all 100k instances in one draw(6, 100000); verify motion across frames.
void testComputeParticles100k(Device& dev, rr::Materials& materials) {
    constexpr std::uint32_t N = 100'000;
    rr::ShaderSource cs;
    cs.name = "m2c_particle_sim";
    cs.mode = rr::ShaderMode::Compute;
    cs.buffers = {"particles"};
    cs.uniforms = {{"stepX", r::UniformType::Float}};
    cs.code = R"(
[shader("compute")]
[numthreads(256, 1, 1)]
void csMain(uint3 tid : SV_DispatchThreadID) {
    uint id = tid.x;
    if (id >= 100000u) return;
    bindPass();
    uint off = id * 16u;
    float4 p = asfloat(buffer_particles.Load4(off));
    p.x += u.stepX;
    buffer_particles.Store4(off, asuint(p));
}
)";
    ok(materials.compile(cs));

    rr::ShaderSource gs;
    gs.name = "m2c_particle_draw";
    gs.mode = rr::ShaderMode::Raw;
    gs.buffers = {"particles"};
    gs.code = R"(
struct POut { float4 pos : SV_Position; };
[shader("vertex")]
POut vsMain(uint vid : SV_VertexID, uint iid : SV_VulkanInstanceID) {
    bindMaterial(0u);
    float4 p = asfloat(buffer_particles.Load4(iid * 16u));
    float2 corners[6] = {
        float2(-1.0, -1.0), float2(1.0, -1.0), float2(1.0, 1.0),
        float2(-1.0, -1.0), float2(1.0,  1.0), float2(-1.0, 1.0)
    };
    float2 xy = p.xy + corners[vid] * p.z;
    POut o;
    o.pos = float4(xy, 0.0, 1.0);
    return o;
}
[shader("fragment")]
float4 fsMain(POut i) : SV_Target {
    return float4(1.0, 1.0, 0.0, 1.0);
}
)";
    ok(materials.compile(gs));

    r::Resources res;
    auto tx = res.begin();
    r::BufferData bd;
    bd.usage = r::BufferUsage::Storage | r::BufferUsage::TransferDst;
    bd.size = std::size_t{N} * 16u;
    bd.data.resize(bd.size);
    for (std::uint32_t i = 0; i < N; ++i) {
        const float init[4]{-0.5f, 0.0f, 0.08f, 0.0f};
        std::memcpy(bd.data.data() + std::size_t{i} * 16u, init, sizeof(init));
    }
    auto bufH = value(tx.buffer(std::move(bd), "particles_100k"));
    ok(tx.commit());

    r::World w;
    ok(r::install(w));
    auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 0, 3}, {}, {1, 1, 1}}));
    ok(w.add(cam, r::Lens{}));

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);

    rr::Options opt;
    opt.clear = {0, 0, 0, 1};
    rr::RenderPassDesc sim;
    sim.name = "particle_sim";
    sim.kind = rr::PassKind::Compute;
    sim.slot = rr::PassSlot::BeforePost;
    sim.shader = "m2c_particle_sim";
    sim.dispatch = {(N + 255u) / 256u, 1, 1};
    sim.uniforms["stepX"] = r::UniformValue::fromFloat(0.5f);
    sim.buffers["particles"] = {bufH, rr::BufferAccess::ReadWrite};

    rr::RenderPassDesc draw;
    draw.name = "particle_draw";
    draw.kind = rr::PassKind::Graphics;
    draw.slot = rr::PassSlot::BeforePost;
    draw.shader = "m2c_particle_draw";
    draw.after = {"particle_sim"};
    draw.draw.vertices = 6;
    draw.draw.instances = N;
    draw.buffers["particles"] = {bufH, rr::BufferAccess::Read};
    opt.pipeline.passes = {sim, draw};

    rr::Stats st1{}, st2{};
    // Frame 1: -0.5 + 0.5 = 0.0 (center x=32 yellow, right x=48 black).
    const auto f1 = drawOne(dev, renderer, cache, w, res, 64, 64, opt, 1, &st1);
    CHECK(st1.dispatches >= 1);
    const auto f1Center = pixel(f1, 64, 32, 32);
    const auto f1Right = pixel(f1, 64, 48, 32);
    CHECK(f1Center[0] > 200 && f1Center[1] > 200 && f1Center[2] < 40);
    CHECK(f1Right[0] < 20 && f1Right[1] < 20);

    // Frame 2: 0.0 + 0.5 = +0.5 (center x=32 black, right x=48 yellow).
    const auto f2 = drawOne(dev, renderer, cache, w, res, 64, 64, opt, 2, &st2);
    const auto f2Center = pixel(f2, 64, 32, 32);
    const auto f2Right = pixel(f2, 64, 48, 32);
    CHECK(f2Center[0] < 20 && f2Center[1] < 20);
    CHECK(f2Right[0] > 200 && f2Right[1] > 200 && f2Right[2] < 40);
}

// 4. Negative pipeline validation checks.
void testNegativePipeline(Device& dev, rr::Materials& materials) {
    r::Resources res;
    auto tx = res.begin();
    r::TextureData noRt;
    noRt.width = 4;
    noRt.height = 4;
    noRt.usage = r::TextureUsage::Sampled;
    noRt.pixels.assign(64, 255);
    auto sampledOnly = value(tx.texture(noRt, "sampled_only"));
    ok(tx.commit());

    r::World w;
    ok(r::install(w));
    auto cam = value(w.create());
    ok(w.add(cam, r::Lens{}));
    auto frame = value(r::extract(w, res, 1));

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);
    ok(cache.prepare(*frame));
    auto target = value(dev.createTexture({32, 32, Format::RGBA8Unorm, RenderTarget, "neg target"}));

    auto expectFail = [&](rr::Options opt) {
        opt.resources = &res;
        auto list = dev.commands();
        auto resDraw = renderer.draw(*frame, list, target, opt);
        CHECK(std::holds_alternative<Error>(resDraw));
    };

    // Empty pass name.
    { rr::Options o; rr::RenderPassDesc p; o.pipeline.passes = {p}; expectFail(o); }
    // Reserved target name.
    { rr::Options o; o.pipeline.targets.push_back({"sceneColor", 16, 16, 0, r::PixelFormat::RGBA8, r::TextureUsage::RenderTarget}); expectFail(o); }
    // Duplicate target name.
    { rr::Options o; o.pipeline.targets = {{"t", 16, 16, 0, r::PixelFormat::RGBA8, r::TextureUsage::RenderTarget},
                                           {"t", 16, 16, 0, r::PixelFormat::RGBA8, r::TextureUsage::RenderTarget}}; expectFail(o); }
    // Zero dispatch dimension.
    { rr::Options o; rr::RenderPassDesc p; p.name = "c"; p.kind = rr::PassKind::Compute; p.shader = "m2c_particle_sim"; p.dispatch = {0, 1, 1}; o.pipeline.passes = {p}; expectFail(o); }
    // Unknown outputTarget.
    { rr::Options o; rr::RenderPassDesc p; p.name = "g"; p.shader = "m2c_edge_detect"; p.outputTarget = "missing_rt"; o.pipeline.passes = {p}; expectFail(o); }
    // Missing required uniform on compute shader.
    { rr::Options o; rr::RenderPassDesc p; p.name = "c"; p.kind = rr::PassKind::Compute; p.shader = "m2c_particle_sim"; o.pipeline.passes = {p}; expectFail(o); }
    // Graphics pass reading & writing the same named RT.
    { rr::Options o; o.pipeline.targets.push_back({"rt", 16, 16, 0, r::PixelFormat::RGBA8, r::TextureUsage::RenderTarget | r::TextureUsage::Sampled});
      rr::RenderPassDesc p; p.name = "rw"; p.shader = "m2c_edge_comp"; p.outputTarget = "rt"; p.textures["edgeTex"] = {"rt", {}, {}, {}};
      o.pipeline.passes = {p}; expectFail(o); }
    // outputTexture without RenderTarget usage.
    { rr::Options o; rr::RenderPassDesc p; p.name = "o"; p.shader = "m2c_edge_detect"; p.outputTexture = sampledOnly; o.pipeline.passes = {p}; expectFail(o); }

    cache.complete(1, res);
    dev.destroy(target);
}

}  // namespace

void runCustomPassTests(Device& device) {
    auto compiler = value(ShaderCompiler::create());
    auto materials = value(rr::Materials::create(*compiler));
    testDepthOutline(device, *materials);
    testOffscreenMonitor(device, *materials);
    testComputeParticles100k(device, *materials);
    testNegativePipeline(device, *materials);
    runPassCompositionTests(device, *materials);
}
