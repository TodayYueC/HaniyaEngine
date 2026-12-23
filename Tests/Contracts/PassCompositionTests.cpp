// How custom passes compose with the rest of the frame (linked into RenderGraphTests):
// 1. source(uv) from a scaled target covers the whole image; 2. the 2D canvas survives and stays above
// late passes; 3. AfterPost sampling keeps float precision on linear targets.
#include "RendererTestSupport.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace renderertest;

namespace {

float halfAt(const std::vector<std::uint8_t>& texels, std::uint32_t width, std::uint32_t x, std::uint32_t y, int channel) {
    std::uint16_t h = 0;
    std::memcpy(&h, texels.data() + (std::size_t{y} * width + x) * 8 + std::size_t(channel) * 2, 2);
    const int exponent = (h >> 10) & 31;
    const float mantissa = static_cast<float>(h & 1023);
    CHECK(exponent != 31 && !(h & 0x8000));
    return exponent ? std::ldexp(1024.0f + mantissa, exponent - 25) : std::ldexp(mantissa, -24);
}

r::MaterialHandle unlit(r::Resources::Transaction& tx, r::Color color, const char* name) {
    r::MaterialData m;
    m.baseColor = color;
    m.unlit = true;
    return value(tx.material(m, name));
}

// A 2-unit-high orthographic camera, so world -1..1 fills a square target.
void addCamera(r::World& w) {
    auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 0, 3}, {}, {1, 1, 1}}));
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 2.0f;
    ok(w.add(cam, lens));
}

void addQuad(r::World& w, r::MeshHandle mesh, r::MaterialHandle mat, float x, float y, bool canvas = false) {
    auto e = value(w.create());
    ok(w.setTransform(e, {{x, y, 0}, {}, {1, 1, 1}}));
    ok(w.add(e, makeInst(mesh, mat)));
    if (canvas) ok(w.add(e, r::Canvas{0, 0}));
}

void compilePass(rr::Materials& materials, const char* name, const char* code, std::vector<r::ShaderTexture> textures = {}) {
    rr::ShaderSource s;
    s.name = name;
    s.mode = rr::ShaderMode::Pass;
    s.textures = std::move(textures);
    s.code = code;
    ok(materials.compile(s));
}

void testScaledSource(Device& dev, rr::Materials& materials) {
    compilePass(materials, "m2c_copy", "float4 effect(float2 uv) { return source(uv); }\n");
    compilePass(materials, "m2c_show_half", "float4 effect(float2 uv) { return sample_halfTex(uv); }\n", {"halfTex"});
    rr::EffectSource legacy;
    legacy.name = "m2c_copy_effect";
    legacy.code = "float4 effect(float2 uv) { return source(uv); }\n";
    ok(materials.compile(legacy));

    r::Resources res;
    auto tx = res.begin();
    auto quad = value(tx.mesh(makeQuad(0.5f, 0.5f), "quadrant"));
    auto red = unlit(tx, {1, 0, 0, 1}, "red");
    auto green = unlit(tx, {0, 1, 0, 1}, "green");
    ok(tx.commit());
    r::World w;
    ok(r::install(w));
    addCamera(w);
    addQuad(w, quad, red, -0.5f, 0.5f);    // top left
    addQuad(w, quad, green, 0.5f, -0.5f);  // bottom right

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);
    std::uint64_t frame = 0;
    for (const char* shader : {"m2c_copy", "m2c_copy_effect"})
        for (const float scale : {0.5f, 1.0f, 2.0f}) {
            rr::Options opt;
            opt.clear = {0, 0, 0, 1};
            opt.pipeline.targets.push_back({"half", 0, 0, scale, r::PixelFormat::RGBA8,
                                            r::TextureUsage::RenderTarget | r::TextureUsage::Sampled});
            rr::RenderPassDesc copy;
            copy.name = "copy";
            copy.shader = shader;
            copy.outputTarget = "half";
            copy.textures["sc"] = {"sceneColor", {}, {}, {}};
            rr::RenderPassDesc show;
            show.name = "show";
            show.shader = "m2c_show_half";
            show.textures["halfTex"] = {"half", {}, r::Filter::Nearest, r::Wrap::Clamp};
            opt.pipeline.passes = {copy, show};
            const auto rgba = renderImg(dev, renderer, cache, w, res, 64, 64, opt, ++frame);
            CHECK(near(pixel(rgba, 64, 16, 16), {255, 0, 0, 255}));
            CHECK(near(pixel(rgba, 64, 48, 48), {0, 255, 0, 255}));
            CHECK(near(pixel(rgba, 64, 48, 16), {0, 0, 0, 255}));
        }
}

void testCanvasAboveLatePasses(Device& dev, rr::Materials& materials) {
    compilePass(materials, "m2c_blue", "float4 effect(float2 uv) { return float4(0.0, 0.0, 1.0, 1.0); }\n");
    r::Resources res;
    auto tx = res.begin();
    auto quad = value(tx.mesh(makeQuad(0.4f, 0.4f), "ui"));
    auto red = unlit(tx, {1, 0, 0, 1}, "ui red");
    ok(tx.commit());
    r::World w;
    ok(r::install(w));
    addCamera(w);
    addQuad(w, quad, red, 0, 0, true);

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);
    std::uint64_t frame = 0;
    for (const auto slot : {rr::PassSlot::AfterOpaque, rr::PassSlot::AfterTransparent, rr::PassSlot::BeforePost, rr::PassSlot::AfterPost}) {
        rr::Options opt;
        opt.clear = {0, 0, 0, 1};
        rr::RenderPassDesc fill;
        fill.name = "fill";
        fill.slot = slot;
        fill.shader = "m2c_blue";
        opt.pipeline.passes = {fill};
        rr::Stats stats;
        const auto rgba = renderImg(dev, renderer, cache, w, res, 64, 64, opt, ++frame, &stats);
        CHECK(near(pixel(rgba, 64, 32, 32), {255, 0, 0, 255}));
        CHECK(near(pixel(rgba, 64, 4, 4), {0, 0, 255, 255}));
        CHECK(!stats.passes.empty() && stats.passes.back() == "canvas");
    }
}

void testLinearAfterPost(Device& dev, rr::Materials& materials) {
    r::Resources res;
    auto tx = res.begin();
    auto quad = value(tx.mesh(makeQuad(1.5f, 1.5f), "full"));
    auto dark = unlit(tx, {0.002f, 0.0055f, 0.5f, 1}, "dark");  // red and green fall between 8-bit steps
    ok(tx.commit());
    r::World w;
    ok(r::install(w));
    addCamera(w);
    addQuad(w, quad, dark, 0, 0);

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);
    rr::Options opt;
    opt.atmosphere = bareAtm();
    opt.atmosphere->toneMap = rr::ToneMap::None;
    rr::RenderPassDesc post;
    post.name = "post_copy";
    post.slot = rr::PassSlot::AfterPost;
    post.shader = "m2c_copy";
    post.textures["sc"] = {"sceneColor", {}, {}, {}};
    opt.pipeline.passes = {post};

    const auto linear = renderImg(dev, renderer, cache, w, res, 16, 16, opt, 1, nullptr, Format::RGBA16Float);
    CHECK(std::abs(halfAt(linear, 16, 8, 8, 0) - 0.002f) < 0.00005f);
    CHECK(std::abs(halfAt(linear, 16, 8, 8, 1) - 0.0055f) < 0.0001f);
    CHECK(std::abs(halfAt(linear, 16, 8, 8, 2) - 0.5f) < 0.002f);
    // sRGB(0.002, 0.0055, 0.5) = (6.6, 16.3, 187.5); an 8-bit linear step in between gives 13 for red.
    const auto srgb = renderImg(dev, renderer, cache, w, res, 16, 16, opt, 2, nullptr, Format::RGBA8Srgb);
    CHECK(near(pixel(srgb, 16, 8, 8), {7, 16, 188, 255}, 1));
}

}  // namespace

void runPassCompositionTests(Device& device, rr::Materials& materials) {
    testScaledSource(device, materials);
    testCanvasAboveLatePasses(device, materials);
    testLinearAfterPost(device, materials);
}
