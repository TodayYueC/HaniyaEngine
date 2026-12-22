// M2-C3: Default Atmosphere verification (dual-adapter VVL + sync validation):
// - std::nullopt baseline compatibility
// - HDR RGBA16F > 1.0 across AgX / ACESFilmic / Neutral / None + exposure
// - Bloom on/off + zero-pass when disabled or intensity == 0
// - Distance & height fog + Canvas unaffected
// - Default sky & custom ShaderHook::Sky IBL + dirty-key cache (iblRebuilds == 1 -> 0 -> 1)
// - 1D (N x 1) & 3D strip (N^2 x N) linear LUT + invalid size / sRGB rejection
#include "GpuSupport.hpp"
#include <haniya/render/Components.hpp>
#include <haniya/renderer/Renderer.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

void runAtmosphereIblAndLutTests(Device& dev, rr::Materials& materials);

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

std::vector<std::uint8_t> renderImg(Device& dev, rr::Renderer& renderer, r::DeviceCache& cache,
                                    r::World& w, r::Resources& res, std::uint32_t width, std::uint32_t height,
                                    rr::Options opt, std::uint64_t frameNum, rr::Stats* outStats = nullptr) {
    opt.resources = &res;
    auto frame = value(r::extract(w, res, frameNum));
    ok(cache.prepare(*frame));
    auto target = value(dev.createTexture({width, height, Format::RGBA8Unorm, RenderTarget | CopySource, "atm target"}));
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

rr::Atmosphere bareAtm() {
    rr::Atmosphere a;
    a.bloom.enabled = false;
    a.fog.enabled = false;
    a.sky.mode = rr::SkyMode::None;
    a.ibl.enabled = false;
    return a;
}

bool hasPassPrefix(const rr::Stats& st, std::string_view prefix) {
    return std::any_of(st.passes.begin(), st.passes.end(),
                       [&](const std::string& p) { return p.starts_with(prefix); });
}

void testBaselineAndTonemap(Device& dev, rr::Materials& materials) {
    rr::ShaderSource hdrSh;
    hdrSh.name = "m2c_hdr_emit";
    hdrSh.mode = rr::ShaderMode::Hooks;
    hdrSh.hooks = rr::ShaderHook::Surface;
    hdrSh.uniforms = {{"col", r::UniformType::Vec3}};
    hdrSh.code = R"(
void surface(inout Surface s, SurfaceContext ctx) {
    s.albedo = float4(0.0, 0.0, 0.0, 1.0);
    s.emissive = u.col;
}
)";
    ok(materials.compile(hdrSh));

    r::Resources res;
    auto tx = res.begin();
    auto q = value(tx.mesh(makeQuad(1.5f, 1.5f), "q"));
    r::MaterialData unlitRed;
    unlitRed.baseColor = {1, 0, 0, 1};
    unlitRed.unlit = true;
    auto redM = value(tx.material(unlitRed, "red"));

    r::MaterialData unlitGrey;
    unlitGrey.baseColor = {0.18f, 0.18f, 0.18f, 1};
    unlitGrey.unlit = true;
    auto greyM = value(tx.material(unlitGrey, "grey"));

    r::MaterialData hdrMat;
    hdrMat.shader = "m2c_hdr_emit";
    hdrMat.uniforms["col"] = r::UniformValue::fromVec3(6.0f, 2.0f, 0.5f);
    auto hdrM = value(tx.material(hdrMat, "hdr"));
    ok(tx.commit());

    r::World w;
    ok(r::install(w));
    auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 0, 3}, {}, {1, 1, 1}}));
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 2.0f;
    ok(w.add(cam, lens));
    auto e = value(w.create());
    ok(w.add(e, makeInst(q, redM)));

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);

    // 1. std::nullopt baseline.
    rr::Stats baseSt{};
    const auto base = renderImg(dev, renderer, cache, w, res, 32, 32, rr::Options{}, 1, &baseSt);
    CHECK(near(pixel(base, 32, 16, 16), {255, 0, 0, 255}));
    CHECK(baseSt.iblRebuilds == 0);

    // 2. HDR > 1.0 across AgX / ACESFilmic / Neutral / None + exposure.
    ok(w.remove<r::MeshInstance>(e));
    ok(w.add(e, makeInst(q, hdrM)));
    auto runTm = [&](rr::ToneMap tm, float exposure, std::uint64_t f) {
        rr::Options opt;
        opt.atmosphere = bareAtm();
        opt.atmosphere->toneMap = tm;
        opt.atmosphere->exposure = exposure;
        return pixel(renderImg(dev, renderer, cache, w, res, 32, 32, opt, f), 32, 16, 16);
    };
    const auto agx = runTm(rr::ToneMap::AgX, 1.0f, 2);
    const auto aces = runTm(rr::ToneMap::ACESFilmic, 1.0f, 3);
    const auto neut = runTm(rr::ToneMap::Neutral, 1.0f, 4);
    const auto none = runTm(rr::ToneMap::None, 1.0f, 5);
    const auto agxDim = runTm(rr::ToneMap::AgX, 0.25f, 6);
    CHECK(agx != aces && agx != neut && agx != none);
    // AgX rolls off smoothly without clipping all channels to 255; None clips R & G to 255.
    CHECK(none[0] == 255 && none[1] == 255);
    CHECK(agx[2] < agx[1] && agx[1] < agx[0]);
    CHECK(agxDim[0] < agx[0] && agxDim[1] < agx[1]);

    // 3. AgX maps linear middle grey to display middle grey: encoded once, not twice.
    ok(w.remove<r::MeshInstance>(e));
    ok(w.add(e, makeInst(q, greyM)));
    const auto grey = runTm(rr::ToneMap::AgX, 1.0f, 7);
    for (int c = 0; c < 3; ++c)
        CHECK(grey[c] >= 115 && grey[c] <= 140);
}

void testInvalidSettings(Device& dev, rr::Materials& materials) {
    r::Resources res;
    r::World w;
    ok(r::install(w));
    ok(w.add(value(w.create()), r::Lens{}));
    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);
    auto frame = value(r::extract(w, res, 1));
    ok(cache.prepare(*frame));
    auto target = value(dev.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget, "invalid atm"}));
    auto draw = [&](auto&& change) {
        rr::Options opt;
        opt.resources = &res;
        opt.atmosphere = rr::Atmosphere{};
        change(*opt.atmosphere);
        auto list = dev.commands();
        return renderer.draw(*frame, list, target, opt);
    };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(codeOf(draw([&](auto& a) { a.ibl.intensity = nan; })) == ErrorCode::InvalidValue);
    CHECK(codeOf(draw([&](auto& a) { a.ibl.intensity = -0.5f; })) == ErrorCode::InvalidValue);
    CHECK(codeOf(draw([&](auto& a) { a.fog.sunScatter = -1.0f; })) == ErrorCode::InvalidValue);
    CHECK(codeOf(draw([&](auto& a) { a.sky.sunDirection = r::Vec3{0, nan, 0}; })) == ErrorCode::InvalidValue);
    CHECK(codeOf(draw([&](auto& a) { a.sky.sunColor = r::Vec3{nan, 1, 1}; })) == ErrorCode::InvalidValue);
    // Zero is valid and turns IBL off.
    CHECK(value(draw([&](auto& a) { a.ibl.intensity = 0.0f; })).iblRebuilds == 0);
    cache.complete(1, res);
    dev.destroy(target);
}

void testBloom(Device& dev, rr::Materials& materials) {
    r::Resources res;
    auto tx = res.begin();
    auto smallQ = value(tx.mesh(makeQuad(0.15f, 0.15f), "bright"));
    r::MaterialData hdrMat;
    hdrMat.shader = "m2c_hdr_emit";
    hdrMat.uniforms["col"] = r::UniformValue::fromVec3(8.0f, 8.0f, 8.0f);
    auto m = value(tx.material(hdrMat, "bright_m"));
    ok(tx.commit());

    r::World w;
    ok(r::install(w));
    auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 0, 3}, {}, {1, 1, 1}}));
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 2.0f;
    ok(w.add(cam, lens));
    ok(w.add(value(w.create()), makeInst(smallQ, m)));

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);

    rr::Options offOpt;
    offOpt.clear = {0, 0, 0, 1};
    offOpt.atmosphere = bareAtm();
    rr::Stats stOff{}, stZero{}, stOn{};
    const auto imgOff = renderImg(dev, renderer, cache, w, res, 64, 64, offOpt, 1, &stOff);
    CHECK(!hasPassPrefix(stOff, "bloom."));

    rr::Options zeroOpt = offOpt;
    zeroOpt.atmosphere->bloom.enabled = true;
    zeroOpt.atmosphere->bloom.intensity = 0.0f;
    (void)renderImg(dev, renderer, cache, w, res, 64, 64, zeroOpt, 2, &stZero);
    CHECK(!hasPassPrefix(stZero, "bloom."));

    rr::Options onOpt = offOpt;
    onOpt.atmosphere->bloom.enabled = true;
    onOpt.atmosphere->bloom.threshold = 1.0f;
    onOpt.atmosphere->bloom.intensity = 0.8f;
    onOpt.atmosphere->bloom.iterations = 4;
    const auto imgOn = renderImg(dev, renderer, cache, w, res, 64, 64, onOpt, 3, &stOn);
    CHECK(hasPassPrefix(stOn, "bloom.down.0"));

    // Neighbor pixel outside the small center quad (center is 32,32; quad spans ~27..37).
    const auto pOff = pixel(imgOff, 64, 22, 32);
    const auto pOn = pixel(imgOn, 64, 22, 32);
    CHECK(pOff[0] < 5 && pOn[0] > pOff[0] + 15);
}

void testFogAndCanvas(Device& dev, rr::Materials& materials) {
    r::Resources res;
    auto tx = res.begin();
    auto q = value(tx.mesh(makeQuad(0.45f, 0.45f), "fq"));
    r::MaterialData darkM;
    darkM.baseColor = {0.02f, 0.02f, 0.02f, 1.0f};
    darkM.roughness = 1.0f;
    auto dMat = value(tx.material(darkM, "dark"));
    r::MaterialData uiM;
    uiM.baseColor = {1.0f, 0.0f, 0.0f, 1.0f};
    uiM.unlit = true;
    auto uiMat = value(tx.material(uiM, "ui"));
    ok(tx.commit());

    r::World w;
    ok(r::install(w));
    auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 0, 0}, {}, {1, 1, 1}}));
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 4.0f;
    lens.nearPlane = 0.1f;
    lens.farPlane = 200.0f;
    ok(w.add(cam, lens));

    // Left-top: near (z=-3, y=+1); Right-top: far-high (z=-55, y=+1); Right-bottom: far-low (z=-55, y=-1).
    auto addQ = [&](float x, float y, float z) {
        auto e = value(w.create());
        ok(w.setTransform(e, {{x, y, z}, {}, {1, 1, 1}}));
        ok(w.add(e, makeInst(q, dMat)));
    };
    addQ(-1.0f, 1.0f, -3.0f);
    addQ( 1.0f, 1.0f, -55.0f);
    addQ( 1.0f, -1.0f, -55.0f);

    // Canvas UI quad in bottom-left quadrant (must NOT be fogged or tone-mapped).
    auto ui = value(w.create());
    ok(w.setTransform(ui, {{-1.0f, -1.0f, -55.0f}, {}, {1, 1, 1}}));
    ok(w.add(ui, makeInst(q, uiMat)));
    ok(w.add(ui, r::Canvas{0, 0}));

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);

    rr::Options opt;
    opt.clear = {0, 0, 0, 1};
    opt.atmosphere = bareAtm();
    opt.atmosphere->toneMap = rr::ToneMap::None;
    opt.atmosphere->fog.enabled = true;
    opt.atmosphere->fog.density = 0.06f;
    opt.atmosphere->fog.start = 1.0f;
    opt.atmosphere->fog.end = 80.0f;
    opt.atmosphere->fog.height = -1.0f;
    opt.atmosphere->fog.heightFalloff = 0.8f;
    opt.atmosphere->fog.color = {0.1f, 0.4f, 0.9f};
    opt.atmosphere->fog.sunScatter = 0.0f;

    const auto rgba = renderImg(dev, renderer, cache, w, res, 64, 64, opt, 1);
    const auto pNear = pixel(rgba, 64, 16, 16);
    const auto pFarHigh = pixel(rgba, 64, 48, 16);
    const auto pFarLow = pixel(rgba, 64, 48, 48);
    const auto pUi = pixel(rgba, 64, 16, 48);
    CHECK(pFarHigh[2] > pNear[2] + 30);
    CHECK(pFarLow[2] > pFarHigh[2] + 10);
    CHECK(near(pUi, {255, 0, 0, 255}));
}

}  // namespace

int main(int argc, char** argv) try {
    const bool required = argc == 2 && std::string_view(argv[1]) == "--require-validation";
    CHECK(argc == 1 || required);
    auto result = Instance::create(testInstance());
    if (auto* error = std::get_if<Error>(&result); error && error->code == ErrorCode::GpuUnavailable && !required) {
        std::cout << "SKIP: " << error->message << '\n';
        return 77;
    }
    auto instance = value(std::move(result));
    CHECK(!required || instance->validating());
    int tested = 0;
    for (const auto& adapter : instance->adapters()) {
        if (!adapter.usable()) continue;
        std::cout << "adapter " << adapter.index << ": " << adapter.name << '\n';
        DeviceOptions options;
        options.adapter = adapter.index;
        auto device = value(instance->createDevice(options));
        auto compiler = value(ShaderCompiler::create());
        auto materials = value(rr::Materials::create(*compiler));
        testBaselineAndTonemap(*device, *materials);
        testInvalidSettings(*device, *materials);
        testBloom(*device, *materials);
        testFogAndCanvas(*device, *materials);
        runAtmosphereIblAndLutTests(*device, *materials);
        ok(device->waitIdle());
        ++tested;
    }
    CHECK(tested > 0);
    requireClean(*instance);
    std::cout << "AtmosphereTests: " << tested << " adapter(s) passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
