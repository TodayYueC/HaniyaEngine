// M2-C3: IBL + dirty-key cache and 1D/3D LUT verification (linked into AtmosphereTests).
#include "GpuSupport.hpp"
#include <haniya/render/Components.hpp>
#include <haniya/renderer/Renderer.hpp>

#include <cmath>
#include <cstdint>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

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
    auto target = value(dev.createTexture({width, height, Format::RGBA8Unorm, RenderTarget | CopySource, "ibl target"}));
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

}  // namespace

void runAtmosphereIblAndLutTests(Device& dev, rr::Materials& materials) {
    // 1. Default sky + custom ShaderHook::Sky IBL + dirty-key cache.
    {
        rr::ShaderSource customSky;
        customSky.name = "m2c_red_sky";
        customSky.mode = rr::ShaderMode::Hooks;
        customSky.hooks = rr::ShaderHook::Sky;
        customSky.code = R"(
float3 sky(float3 dir, EnvContext env) {
    return float3(2.5, 0.05, 0.05);
}
)";
        ok(materials.compile(customSky));

        r::Resources res;
        auto tx = res.begin();
        auto q = value(tx.mesh(makeQuad(1.2f, 1.2f), "ibl_q"));
        r::MaterialData mat;
        mat.baseColor = {0.8f, 0.8f, 0.8f, 1.0f};
        mat.metallic = 0.25f;
        mat.roughness = 0.25f;
        auto m = value(tx.material(mat, "ibl_m"));
        ok(tx.commit());

        r::World w;
        ok(r::install(w));
        auto cam = value(w.create());
        ok(w.setTransform(cam, {{0, 0, 3}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.orthographic = true;
        lens.height = 2.0f;
        ok(w.add(cam, lens));
        ok(w.add(value(w.create()), makeInst(q, m)));

        rr::GpuDevice objects(dev);
        r::DeviceCache cache(objects);
        rr::Renderer renderer(dev, objects, cache, materials);

        rr::Options opt;
        opt.atmosphere = bareAtm();
        opt.atmosphere->sky.mode = rr::SkyMode::Gradient;
        opt.atmosphere->sky.zenith = {0.05f, 0.15f, 2.5f};
        opt.atmosphere->sky.horizon = {0.05f, 0.20f, 2.5f};
        opt.atmosphere->sky.ground = {0.05f, 0.10f, 1.5f};
        opt.atmosphere->ibl.enabled = true;
        opt.atmosphere->ibl.intensity = 1.0f;
        opt.atmosphere->ibl.envSize = 32;
        opt.atmosphere->ibl.irradianceSize = 16;
        opt.atmosphere->ibl.prefilterSize = 32;

        rr::Stats st1{}, st2{}, st3{}, st4{}, st5{};
        const auto blue1 = renderImg(dev, renderer, cache, w, res, 32, 32, opt, 1, &st1);
        CHECK(st1.iblRebuilds == 1);
        const auto pb = pixel(blue1, 32, 16, 16);
        CHECK(pb[2] > pb[0] + 40);

        (void)renderImg(dev, renderer, cache, w, res, 32, 32, opt, 2, &st2);
        CHECK(st2.iblRebuilds == 0);

        opt.atmosphere->ibl.version = 1;
        (void)renderImg(dev, renderer, cache, w, res, 32, 32, opt, 3, &st3);
        CHECK(st3.iblRebuilds == 1);

        opt.skyShader = "m2c_red_sky";
        const auto red1 = renderImg(dev, renderer, cache, w, res, 32, 32, opt, 4, &st4);
        CHECK(st4.iblRebuilds == 1);
        const auto pr = pixel(red1, 32, 16, 16);
        CHECK(pr[0] > pr[2] + 40);

        (void)renderImg(dev, renderer, cache, w, res, 32, 32, opt, 5, &st5);
        CHECK(st5.iblRebuilds == 0);
    }

    // 2. 1D (16x1) & 3D strip (64x8) linear LUT + invalid size / sRGB rejection.
    {
        r::Resources res;
        auto tx = res.begin();
        auto q = value(tx.mesh(makeQuad(1.5f, 1.5f), "lq"));
        r::MaterialData mat;
        mat.baseColor = {0.8f, 0.1f, 0.1f, 1.0f};
        mat.unlit = true;
        auto m = value(tx.material(mat, "lm"));

        r::TextureData lut1d;
        lut1d.width = 16;
        lut1d.height = 1;
        lut1d.srgb = false;
        lut1d.pixels.resize(16 * 4);
        for (std::uint32_t x = 0; x < 16; ++x) {
            const float t = static_cast<float>(x) / 15.0f;
            lut1d.pixels[x * 4 + 0] = static_cast<std::uint8_t>(std::round((1.0f - t) * 255.0f));
            lut1d.pixels[x * 4 + 1] = static_cast<std::uint8_t>(std::round(t * 255.0f));
            lut1d.pixels[x * 4 + 2] = static_cast<std::uint8_t>(std::round((1.0f - t) * 255.0f));
            lut1d.pixels[x * 4 + 3] = 255;
        }
        auto lut1dH = value(tx.texture(lut1d, "lut1d"));

        r::TextureData lut3d;
        lut3d.width = 64;
        lut3d.height = 8;
        lut3d.srgb = false;
        lut3d.pixels.resize(64 * 8 * 4);
        for (std::uint32_t b = 0; b < 8; ++b)
            for (std::uint32_t g = 0; g < 8; ++g)
                for (std::uint32_t r0 = 0; r0 < 8; ++r0) {
                    const std::uint32_t x = b * 8 + r0;
                    const std::size_t idx = (std::size_t{g} * 64 + x) * 4;
                    lut3d.pixels[idx + 0] = static_cast<std::uint8_t>(std::round(static_cast<float>(b) / 7.0f * 255.0f));
                    lut3d.pixels[idx + 1] = static_cast<std::uint8_t>(std::round(static_cast<float>(g) / 7.0f * 255.0f));
                    lut3d.pixels[idx + 2] = static_cast<std::uint8_t>(std::round(static_cast<float>(r0) / 7.0f * 255.0f));
                    lut3d.pixels[idx + 3] = 255;
                }
        auto lut3dH = value(tx.texture(lut3d, "lut3d"));

        auto makeBad = [&](std::uint32_t w0, std::uint32_t h0, bool srgb, const char* nm) {
            r::TextureData td;
            td.width = w0;
            td.height = h0;
            td.srgb = srgb;
            td.pixels.assign(std::size_t{w0} * h0 * 4, 128);
            return value(tx.texture(td, nm));
        };
        auto bad1x1 = makeBad(1, 1, false, "bad1x1");
        auto bad10x4 = makeBad(10, 4, false, "bad10x4");
        auto badSrgb = makeBad(16, 1, true, "badSrgb");
        ok(tx.commit());

        r::World w;
        ok(r::install(w));
        auto cam = value(w.create());
        ok(w.setTransform(cam, {{0, 0, 3}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.orthographic = true;
        lens.height = 2.0f;
        ok(w.add(cam, lens));
        ok(w.add(value(w.create()), makeInst(q, m)));

        rr::GpuDevice objects(dev);
        r::DeviceCache cache(objects);
        rr::Renderer renderer(dev, objects, cache, materials);

        rr::Options opt;
        opt.atmosphere = bareAtm();
        opt.atmosphere->toneMap = rr::ToneMap::None;
        const auto pPlain = pixel(renderImg(dev, renderer, cache, w, res, 32, 32, opt, 1), 32, 16, 16);
        CHECK(pPlain[0] > 180 && pPlain[2] < 110);

        opt.atmosphere->lut.texture = lut1dH;
        const auto p1d = pixel(renderImg(dev, renderer, cache, w, res, 32, 32, opt, 2), 32, 16, 16);
        CHECK(p1d[0] < pPlain[0] - 80 && p1d[2] > pPlain[2] + 80);

        opt.atmosphere->lut.texture = lut3dH;
        const auto p3d = pixel(renderImg(dev, renderer, cache, w, res, 32, 32, opt, 3), 32, 16, 16);
        CHECK(p3d[2] > 180 && p3d[0] < 110);

        auto frame = value(r::extract(w, res, 4));
        ok(cache.prepare(*frame));
        auto target = value(dev.createTexture({32, 32, Format::RGBA8Unorm, RenderTarget, "lut neg"}));
        for (auto bad : {bad1x1, bad10x4, badSrgb}) {
            opt.atmosphere->lut.texture = bad;
            opt.resources = &res;
            auto list = dev.commands();
            CHECK(std::holds_alternative<Error>(renderer.draw(*frame, list, target, opt)));
        }
        cache.complete(4, res);
        dev.destroy(target);
    }
}
