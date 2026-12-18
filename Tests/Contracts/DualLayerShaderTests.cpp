// M2-B Vulkan acceptance tests (VVL 0 errors): vertex hook lockstep (color + shadow + GPU ID pick),
// displacementBounds culling, light/surface/sky/fog hooks, full PBR slots, Raw escape hatch with
// custom VertexLayout + 6 uniforms + custom texture + read-only SSBO + pipeline states, and rollback.
#include "GpuSupport.hpp"

#include <haniya/render/Components.hpp>
#include <haniya/renderer/Renderer.hpp>

#include <cmath>
#include <cstring>
#include <iostream>
#include <regex>
#include <vector>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

void testRawEscapeHatchAndRollback(Device& dev, rr::Materials& materials);
void runMaterialRejectionTests(Device& dev, rr::Materials& materials);
void runShaderDataDecodeTest(Device& dev, rr::Materials& materials);

namespace m2btest {
r::MeshData makeQuad(float half, float z = 0.0f) {
    r::MeshData m;
    m.positions = {{-half, -half, z}, {half, -half, z}, {half, half, z}, {-half, half, z}};
    m.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    m.uvs = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

r::TextureData makeSolidTex(std::uint8_t r0, std::uint8_t g0, std::uint8_t b0, std::uint8_t a0, bool srgb = false) {
    r::TextureData t;
    t.width = 2; t.height = 2;
    t.format = r::PixelFormat::RGBA8;
    t.srgb = srgb;
    t.pixels = {r0, g0, b0, a0, r0, g0, b0, a0, r0, g0, b0, a0, r0, g0, b0, a0};
    return t;
}

r::MeshInstance makeInst(r::MeshHandle m, r::MaterialHandle mat, bool castShadows = true) {
    r::MeshInstance mi;
    mi.mesh = m;
    mi.materials[0] = mat;
    mi.castShadows = castShadows;
    return mi;
}

struct Drawn {
    std::vector<std::uint8_t> rgba;
    std::vector<std::uint32_t> ids;
    rr::Stats stats;
};

Drawn renderFrame(Device& dev, rr::Materials& materials, r::World& w, r::Resources& res,
                  std::uint32_t W, std::uint32_t H, rr::Options opt = {}, std::uint64_t frameNo = 1) {
    r::FrameExtractor ex;
    auto frame = value(ex.extract(w, res, frameNo, nullptr, frameNo));
    rr::GpuDevice gdev(dev);
    r::DeviceCache cache(gdev);
    rr::Renderer renderer(dev, gdev, cache, materials);
    auto color = value(dev.createTexture({W, H, Format::RGBA8Unorm, RenderTarget | CopySource, "m2b color"}));
    auto ids = value(dev.createTexture({W, H, Format::R32Uint, RenderTarget | CopySource, "m2b ids"}));
    ok(cache.prepare(*frame));
    auto list = dev.commands();
    auto st = value(renderer.draw(*frame, list, color, opt));
    rr::Options idOpt = opt;
    idOpt.skyShader.clear();
    idOpt.fogShader.clear();
    value(renderer.drawIds(*frame, list, ids, idOpt));
    const auto ticket = value(dev.submit(std::move(list)));
    ok(dev.wait(ticket));
    cache.complete(frame->key.frame, res);
    auto rgba = value(dev.read(color));
    auto rawIds = value(dev.read(ids));
    dev.destroy(color);
    dev.destroy(ids);
    Drawn out;
    out.rgba = std::move(rgba);
    out.ids.resize(rawIds.size() / 4);
    std::memcpy(out.ids.data(), rawIds.data(), rawIds.size());
    out.stats = std::move(st);
    return out;
}

std::array<std::uint8_t, 4> pxAt(const std::vector<std::uint8_t>& rgba, std::uint32_t W, std::uint32_t x, std::uint32_t y) {
    const std::size_t o = (std::size_t(y) * W + x) * 4;
    return {rgba[o], rgba[o + 1], rgba[o + 2], rgba[o + 3]};
}
}  // namespace m2btest

namespace {
using namespace m2btest;

haniya::world::Quat rotAxis(float ax, float ay, float az, float angle) {
    const float h = angle * 0.5f, s = std::sin(h), c = std::cos(h);
    return {ax * s, ay * s, az * s, c};
}

r::MeshData makeGroundPlane(float half, float y) {
    r::MeshData m;
    m.positions = {{-half, y, half}, {half, y, half}, {half, y, -half}, {-half, y, -half}};
    m.normals = {{0, 1, 0}, {0, 1, 0}, {0, 1, 0}, {0, 1, 0}};
    m.uvs = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

// 1. vertex hook lockstep (color + directional shadow + GPU ID pick) + displacementBounds culling.
void testVertexHookLockstepAndBounds(Device& dev, rr::Materials& materials) {
    rr::ShaderSource vs;
    vs.name = "m2b_shift";
    vs.mode = rr::ShaderMode::Hooks;
    vs.hooks = rr::ShaderHook::Vertex;
    vs.uniforms = {{"shift", r::UniformType::Vec3}};
    vs.code = R"(
void vertex(inout VertexInput v, DrawContext ctx) {
    v.position += u.shift + float3(ctx.time, 0.0, 0.0);
}
)";
    ok(materials.compile(vs));

    r::World w;
    ok(r::install(w));
    r::Resources res;
    auto tx = res.begin();
    auto groundMesh = value(tx.mesh(makeGroundPlane(8.0f, 0.0f), "ground"));
    auto casterMesh = value(tx.mesh(makeGroundPlane(0.6f, 0.0f), "caster"));
    r::MaterialData gMat; gMat.baseColor = {0.9f, 0.9f, 0.9f, 1.0f}; gMat.roughness = 0.9f;
    r::MaterialData cMat;
    cMat.baseColor = {1.0f, 0.0f, 0.0f, 1.0f};
    cMat.unlit = true;
    cMat.shader = "m2b_shift";
    cMat.displacementBounds = {4.0f, 0.5f, 0.5f};
    cMat.uniforms["shift"] = r::UniformValue::fromVec3(1.5f, 0.0f, 0.0f);
    auto gmh = value(tx.material(gMat, "gmat"));
    auto cmh = value(tx.material(cMat, "cmat"));
    ok(tx.commit());

    auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 10, 0}, rotAxis(1, 0, 0, -1.5707963f), {1, 1, 1}}));
    r::Lens lens; lens.orthographic = true; lens.height = 8.0f; lens.nearPlane = 0.1f; lens.farPlane = 30.0f;
    ok(w.add(cam, lens));

    auto sun = value(w.create());
    ok(w.setTransform(sun, {{0, 10, 0}, rotAxis(1, 0, 0, -1.0f), {1, 1, 1}}));
    r::Light dl; dl.kind = r::LightKind::Directional; dl.color = {1, 1, 1}; dl.intensity = 2.0f; dl.castShadows = true;
    ok(w.add(sun, dl));

    auto ground = value(w.create());
    ok(w.add(ground, makeInst(groundMesh, gmh)));

    auto caster = value(w.create());
    ok(w.setTransform(caster, {{0, 2.0f, 0}, {}, {1, 1, 1}}));
    ok(w.add(caster, makeInst(casterMesh, cmh, true)));

    rr::Options opt;
    opt.clear = {0, 0, 0, 1};
    opt.ambient = {0.1f, 0.1f, 0.1f};
    opt.shadows = true;
    opt.time = 0.5f;  // Total X shift = 1.5 + 0.5 = +2.0
    const std::uint32_t W = 128, H = 128;
    const auto d = renderFrame(dev, materials, w, res, W, H, opt, 1);

    const auto idOrig = d.ids[64 * W + 64];
    const auto idShifted = d.ids[64 * W + 96];
    const auto cOrig = pxAt(d.rgba, W, 64, 64);
    const auto cShifted = pxAt(d.rgba, W, 96, 64);
    CHECK(idOrig != idShifted && idShifted != 0);
    CHECK(cShifted[0] > 200 && cShifted[1] < 60);
    CHECK(cOrig[1] > 100);

    int darkOrig = 0, darkShifted = 0;
    for (std::uint32_t y = 8; y < 120; ++y) {
        if (d.ids[y * W + 64] == idOrig && pxAt(d.rgba, W, 64, y)[1] < 120) ++darkOrig;
        if (d.ids[y * W + 96] == idOrig && pxAt(d.rgba, W, 96, y)[1] < 120) ++darkShifted;
    }
    CHECK(darkShifted >= 6 && darkOrig == 0);

    // displacementBounds culling: move caster to x=-6 (outside [-4,4] frustum), shift by +6 into center.
    ok(w.setTransform(caster, {{-6.0f, 2.0f, 0}, {}, {1, 1, 1}}));
    auto tx2 = res.begin();
    cMat.uniforms["shift"] = r::UniformValue::fromVec3(6.0f, 0.0f, 0.0f);
    cMat.displacementBounds = {0.0f, 0.0f, 0.0f};
    ok(tx2.replace(cmh, cMat));
    ok(tx2.commit());
    opt.time = 0.0f;
    opt.frustumCulling = true;
    const auto culled = renderFrame(dev, materials, w, res, W, H, opt, 2);
    CHECK(culled.ids[64 * W + 64] == idOrig);

    auto tx3 = res.begin();
    cMat.displacementBounds = {6.5f, 0.5f, 0.5f};
    ok(tx3.replace(cmh, cMat));
    ok(tx3.commit());
    const auto kept = renderFrame(dev, materials, w, res, W, H, opt, 3);
    CHECK(kept.ids[64 * W + 64] == idShifted && pxAt(kept.rgba, W, 64, 64)[0] > 200);
}

// 2. light hook (toon + warm/cool shadow), surface hook + full PBR slots, sky hook, fog hook.
void testHooksPbrSkyFog(Device& dev, rr::Materials& materials) {
    rr::ShaderSource toon;
    toon.name = "m2b_toon";
    toon.mode = rr::ShaderMode::Hooks;
    toon.hooks = rr::ShaderHook::Light;
    toon.code = R"(
float3 light(Surface s, LightSample l, LightContext ctx) {
    float nl = dot(normalize(s.normal), l.direction);
    float band = (nl * l.shadow > 0.25) ? 1.0 : 0.0;
    float3 warm = float3(1.0, 0.85, 0.6) * l.radiance;
    float3 cool = float3(0.05, 0.15, 0.45) * l.radiance;
    return s.albedo.rgb * lerp(cool, warm, band);
}
)";
    ok(materials.compile(toon));

    rr::ShaderSource surf;
    surf.name = "m2b_surface";
    surf.mode = rr::ShaderMode::Hooks;
    surf.hooks = rr::ShaderHook::Surface;
    surf.code = "void surface(inout Surface s, SurfaceContext ctx) { s.emissive += float3(0.0, 0.5, 0.0); }\n";
    ok(materials.compile(surf));

    rr::ShaderSource sky;
    sky.name = "m2b_sky";
    sky.mode = rr::ShaderMode::Hooks;
    sky.hooks = rr::ShaderHook::Sky;
    sky.code = R"(
float3 sky(float3 dir, EnvContext env) {
    float t = saturate(dir.y * 0.5 + 0.5);
    return lerp(float3(0.05, 0.05, 0.2 + 0.3 * env.time), float3(0.8, 0.4, 0.1), t);
}
)";
    ok(materials.compile(sky));

    rr::ShaderSource sceneFog;
    sceneFog.name = "m2b_scene_fog";
    sceneFog.mode = rr::ShaderMode::Hooks;
    sceneFog.hooks = rr::ShaderHook::Fog;
    sceneFog.code = R"(
float3 fog(float3 color, float depth, float3 worldPos, EnvContext env) {
    float f = saturate((depth - 3.0) / 6.0);
    return lerp(color, float3(0.0, 0.8, 0.9), f);
}
)";
    ok(materials.compile(sceneFog));

    rr::ShaderSource matFog;
    matFog.name = "m2b_mat_fog";
    matFog.mode = rr::ShaderMode::Hooks;
    matFog.hooks = rr::ShaderHook::Fog;
    matFog.uniforms = {{"fogCol", r::UniformType::Vec3}};
    matFog.code = "float3 fog(float3 color, float depth, float3 worldPos, EnvContext env) { return lerp(color, u.fogCol, 0.9); }\n";
    ok(materials.compile(matFog));

    // Sky-only 3D view (0 draw items)
    {
        r::World sw; ok(r::install(sw));
        r::Resources sres;
        auto cam = value(sw.create());
        ok(sw.setTransform(cam, {{0, 0, 5}, {}, {1, 1, 1}}));
        ok(sw.add(cam, r::Lens{}));
        rr::Options o0; o0.skyShader = "m2b_sky"; o0.time = 0.0f;
        rr::Options o1 = o0; o1.time = 1.0f;
        const auto d0 = renderFrame(dev, materials, sw, sres, 64, 64, o0, 1);
        const auto d1 = renderFrame(dev, materials, sw, sres, 64, 64, o1, 2);
        const auto top0 = pxAt(d0.rgba, 64, 32, 4);
        const auto bot0 = pxAt(d0.rgba, 64, 32, 60);
        const auto bot1 = pxAt(d1.rgba, 64, 32, 60);
        CHECK(top0[0] > bot0[0] + 40);
        CHECK(bot1[2] > bot0[2] + 20);
    }

    r::World w; ok(r::install(w));
    r::Resources res;
    auto tx = res.begin();
    auto quad = value(tx.mesh(makeQuad(0.8f), "q"));
    auto nTex = value(tx.texture(makeSolidTex(128, 128, 255, 255), "nrm"));
    auto mrTex = value(tx.texture(makeSolidTex(0, 200, 50, 255), "mr"));
    auto occTex = value(tx.texture(makeSolidTex(25, 25, 25, 255), "occ"));
    auto emTex = value(tx.texture(makeSolidTex(255, 0, 0, 255, true), "em"));

    r::MaterialData toonMat; toonMat.baseColor = {1, 1, 1, 1}; toonMat.shader = "m2b_toon";
    auto toonH = value(tx.material(toonMat, "toon"));

    r::MaterialData pbrMat;
    pbrMat.baseColor = {0.4f, 0.4f, 0.4f, 1.0f};
    pbrMat.normalTexture = nTex; pbrMat.normalScale = 0.5f;
    pbrMat.metallicRoughnessTexture = mrTex;
    pbrMat.occlusionTexture = occTex; pbrMat.occlusionStrength = 1.0f;
    pbrMat.emissiveTexture = emTex; pbrMat.emissive = {0.4f, 0.0f, 0.0f};
    pbrMat.shader = "m2b_surface";
    auto pbrH = value(tx.material(pbrMat, "pbr"));

    r::MaterialData farOpaque; farOpaque.baseColor = {1, 0, 0, 1}; farOpaque.unlit = true;
    auto farOpH = value(tx.material(farOpaque, "far_op"));
    r::MaterialData farBlend; farBlend.baseColor = {1, 0, 0, 0.8f}; farBlend.unlit = true; farBlend.blend = r::BlendMode::AlphaBlend;
    auto farBlH = value(tx.material(farBlend, "far_bl"));
    r::MaterialData perMatFog;
    perMatFog.baseColor = {0, 0, 0, 1}; perMatFog.unlit = true; perMatFog.shader = "m2b_mat_fog";
    perMatFog.uniforms["fogCol"] = r::UniformValue::fromVec3(0.9f, 0.1f, 0.9f);
    auto pmfH = value(tx.material(perMatFog, "pmf"));
    ok(tx.commit());

    auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 0, 6}, {}, {1, 1, 1}}));
    r::Lens lens; lens.orthographic = true; lens.height = 6.0f; lens.nearPlane = 0.1f; lens.farPlane = 30.0f;
    ok(w.add(cam, lens));

    auto sun = value(w.create());
    ok(w.setTransform(sun, {{0, 0, 10}, {}, {1, 1, 1}}));
    r::Light dl; dl.kind = r::LightKind::Directional; dl.color = {1, 1, 1}; dl.intensity = 1.0f; dl.castShadows = true;
    ok(w.add(sun, dl));

    auto pt = value(w.create());
    ok(w.setTransform(pt, {{-2.0f, 0.0f, 2.0f}, {}, {1, 1, 1}}));
    r::Light pl; pl.kind = r::LightKind::Point; pl.color = {0.2f, 0.2f, 0.8f}; pl.intensity = 2.0f; pl.range = 8.0f;
    ok(w.add(pt, pl));

    auto place = [&](r::Vec3 p, haniya::world::Quat q, r::MaterialHandle mh) {
        auto e = value(w.create());
        ok(w.setTransform(e, {p, q, {1, 1, 1}}));
        ok(w.add(e, makeInst(quad, mh)));
    };
    place({-2.0f, 1.5f, 0.0f}, {}, toonH);
    place({ 0.0f, 1.5f, 0.0f}, rotAxis(0, 1, 0, 1.45f), toonH);
    place({ 2.0f, 1.5f, 0.0f}, {}, pbrH);
    place({-2.0f, -1.5f, -4.0f}, {}, farOpH);
    place({ 0.0f, -1.5f, -4.0f}, {}, farBlH);
    place({ 2.0f, -1.5f, -4.0f}, {}, pmfH);

    rr::Options opt; opt.ambient = {0.6f, 0.6f, 0.6f};
    const auto noFog = renderFrame(dev, materials, w, res, 128, 128, opt, 1);
    const auto litPx = pxAt(noFog.rgba, 128, 21, 32);
    const auto coolPx = pxAt(noFog.rgba, 128, 64, 32);
    const auto pbrPx = pxAt(noFog.rgba, 128, 107, 32);
    CHECK(litPx[0] > coolPx[0] + 40);
    CHECK(pbrPx[0] > 100 && pbrPx[1] > 120);

    auto txOcc = res.begin();
    pbrMat.occlusionStrength = 0.0f;
    ok(txOcc.replace(pbrH, pbrMat));
    ok(txOcc.commit());
    const auto noOcc = renderFrame(dev, materials, w, res, 128, 128, opt, 2);
    CHECK(pxAt(noOcc.rgba, 128, 107, 32)[2] > pbrPx[2] + 30);

    opt.fogShader = "m2b_scene_fog";
    const auto fogged = renderFrame(dev, materials, w, res, 128, 128, opt, 3);
    const auto fOp = pxAt(fogged.rgba, 128, 21, 96);
    const auto fBl = pxAt(fogged.rgba, 128, 64, 96);
    const auto fPm = pxAt(fogged.rgba, 128, 107, 96);
    CHECK(fOp[2] > 180 && fOp[0] < 60);
    CHECK(fBl[2] > 150 && fBl[0] < 60);
    CHECK(fPm[0] > 180 && fPm[2] > 180 && fPm[1] < 110);
}
}  // namespace

int main(int argc, char** argv) try {
    const bool requireValidation = argc == 2 && std::string(argv[1]) == "--require-validation";
    CHECK(argc == 1 || requireValidation);
    auto created = Instance::create(testInstance());
    if (auto* error = std::get_if<Error>(&created); error && error->code == ErrorCode::GpuUnavailable) {
        std::cout << "SKIP: " << describe(*error) << '\n';
        return 77;
    }
    auto instance = value(std::move(created));
    int tested = 0;
    for (const auto& adapter : instance->adapters()) {
        if (!adapter.usable()) continue;
        CHECK(!requireValidation || instance->validating());
        std::cout << "adapter " << adapter.index << ": " << adapter.name << '\n';
        auto compiler = value(ShaderCompiler::create());
        auto materials = value(rr::Materials::create(*compiler));
        {
            auto dev = value(instance->createDevice(adapter.index));
            testVertexHookLockstepAndBounds(*dev, *materials);
            testHooksPbrSkyFog(*dev, *materials);
            testRawEscapeHatchAndRollback(*dev, *materials);
            runMaterialRejectionTests(*dev, *materials);
            runShaderDataDecodeTest(*dev, *materials);
            ok(dev->waitIdle());
        }
        ++tested;
    }
    if (!tested) {
        std::cout << "SKIP: no usable Vulkan adapter\n";
        return 77;
    }
    requireClean(*instance);
    std::cout << "DualLayerShaderTests: " << tested << " adapter(s) passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "DualLayerShaderTests FAILED: " << e.what() << '\n';
    return 1;
}
