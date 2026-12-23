// The background and what passes write look the same on a UNORM and on an sRGB target (linked into
// RenderGraphTests). Shaded colour keeps each target's own curve, so only shown colours are compared.
#include "RendererTestSupport.hpp"

using namespace renderertest;

namespace {

using Pixels = std::vector<std::uint8_t>;

struct Stage {
    r::World world;
    r::Resources resources;
    int cameras = 0;

    Stage() {
        ok(r::install(world));
        addCamera({0, 0, 1, 1});
    }
    void addCamera(std::array<float, 4> viewport) {
        const auto camera = value(world.create());
        ok(world.setTransform(camera, {{0, 0, 3}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.viewport = viewport;
        lens.order = cameras++;
        ok(world.add(camera, lens));
    }
};

// Draws the same frame into both kinds of target; the bytes are what a window shows.
struct Pair {
    Device& device;
    rr::Materials& materials;
    Stage stage;
    std::uint64_t number = 0;

    Pixels draw(const rr::Options& options, Format format, int frames) {
        rr::GpuDevice objects(device);
        r::DeviceCache cache(objects);
        rr::Renderer renderer(device, objects, cache, materials);
        Pixels image;
        for (int i = 0; i < frames; ++i)
            image = renderImg(device, renderer, cache, stage.world, stage.resources, 24, 16, options, ++number, nullptr, format);
        return image;
    }
    // `shown` is the expected byte per channel at every pixel.
    void check(const char* what, const rr::Options& options, std::array<int, 3> shown, int frames = 1) {
        for (const auto format : {Format::RGBA8Unorm, Format::RGBA8Srgb}) {
            const auto image = draw(options, format, frames);
            for (std::uint32_t y = 0; y < 16; ++y)
                for (std::uint32_t x = 0; x < 24; ++x) {
                    const auto p = pixel(image, 24, x, y);
                    // One step for the round trip through a 16-bit float image and two curves.
                    if (std::abs(p[0] - shown[0]) > 1 || std::abs(p[1] - shown[1]) > 1 || std::abs(p[2] - shown[2]) > 1) {
                        std::cerr << what << " on " << formatName(format) << " at " << x << "," << y << ": " << int(p[0]) << " " << int(p[1])
                                  << " " << int(p[2]) << ", expected " << shown[0] << " " << shown[1] << " " << shown[2] << "\n";
                        CHECK(false);
                    }
                }
        }
    }
};

rr::RenderPassDesc graphics(const char* name, const char* shader, rr::PassSlot slot) {
    rr::RenderPassDesc pass;
    pass.name = name;
    pass.shader = shader;
    pass.slot = slot;
    return pass;
}

void testBackground(Pair& pair, r::Color clear, std::array<int, 3> shown) {
    rr::Options plain;
    plain.clear = clear;
    pair.check("direct", plain, shown);

    auto options = plain;
    options.effects = {"tone_copy_effect"};
    pair.check("effect", options, shown);
    options.effects = {"tone_copy_effect", "tone_copy_effect"};
    pair.check("two effects", options, shown);

    options = plain;
    options.pipeline.passes = {graphics("copy", "tone_copy", rr::PassSlot::BeforePost)};
    pair.check("pass before post", options, shown);
    options.pipeline.passes = {graphics("copy", "tone_copy", rr::PassSlot::AfterPost)};
    pair.check("pass after post", options, shown);

    options.atmosphere = bareAtm();
    options.atmosphere->toneMap = rr::ToneMap::None;
    pair.check("atmosphere, pass after post", options, shown);
    options.pipeline = {};
    pair.check("atmosphere", options, shown);

    options = plain;
    options.antialias.post = true;
    pair.check("fxaa", options, shown);
    options = plain;
    options.renderScale = .5f;
    pair.check("render scale", options, shown);
    options = plain;
    options.antialias.temporal = true;
    pair.check("taa", options, shown, 3);
    options = plain;
    if (pair.device.adapter().sampleCounts & 4) {
        options.antialias.samples = 4;
        pair.check("msaa", options, shown);
    }
}

// With an atmosphere, passes after post work on the shown colour on either target: what they
// compute, what they clear to and what they blend all come out the same.
void testAfterPost(Pair& pair) {
    rr::Options options;
    options.clear = {51 / 255.f, 102 / 255.f, 204 / 255.f, 1};
    options.atmosphere = bareAtm();
    options.atmosphere->toneMap = rr::ToneMap::None;

    options.pipeline.passes = {graphics("invert", "tone_invert", rr::PassSlot::AfterPost)};
    pair.check("invert", options, {204, 153, 51});
    options.pipeline.passes = {graphics("invert", "tone_invert_effect", rr::PassSlot::AfterPost)};
    pair.check("invert effect", options, {204, 153, 51});

    auto cleared = graphics("cleared", "tone_nothing", rr::PassSlot::AfterPost);
    cleared.clearColor = r::Color{13 / 255.f, 128 / 255.f, 230 / 255.f, 1};
    options.pipeline.passes = {cleared};
    pair.check("clearColor", options, {13, 128, 230});

    auto veil = graphics("veil", "tone_veil", rr::PassSlot::AfterPost);  // white at half opacity
    veil.blend = r::BlendMode::AlphaBlend;
    options.pipeline.passes = {veil};
    pair.check("blend", options, {153, 179, 230});
    for (const auto smooth : {true, false}) {
        options.antialias.post = smooth;
        options.renderScale = smooth ? 1.f : .5f;
        pair.check("blend, then finish", options, {153, 179, 230});
    }
}

// The scene's own passes: clearColor there is linear scene colour on every target.
void testLinearClear(Pair& pair) {
    rr::Options options;
    auto cleared = graphics("cleared", "tone_nothing", rr::PassSlot::BeforePost);
    cleared.clearColor = r::Color{0, 1, 0.5f, 1};
    options.pipeline.passes = {cleared};
    pair.check("linear clearColor", options, {0, 255, 187});  // 186 with gamma 2.2, 188 with the sRGB curve
}

// Effects take turns on two images, so each is sampled, drawn again and sampled again within a frame.
void testChain(Pair& pair) {
    rr::Options options;
    options.clear = {1, 1, 1, 1};
    options.effects = {"tone_half_a", "tone_half_b", "tone_half_c", "tone_half_d"};
    pair.check("four effects", options, {72, 72, 72});  // 1/16: 72.3 with gamma 2.2, 70.7 with the sRGB curve
    options.pipeline.passes = {graphics("copy", "tone_copy", rr::PassSlot::BeforePost), graphics("again", "tone_copy", rr::PassSlot::AfterPost)};
    pair.check("four effects between passes", options, {72, 72, 72});
}

// Several cameras clear their own rectangles.
void testCameras(Device& device, rr::Materials& materials) {
    Pair pair{device, materials, {}};
    pair.stage.addCamera({.5f, 0, .5f, .5f});
    pair.stage.addCamera({0, .5f, .5f, .5f});
    testBackground(pair, {13 / 255.f, 18 / 255.f, 25 / 255.f, 1}, {13, 18, 25});
}

}  // namespace

void runTargetColourTests(Device& device, rr::Materials& materials) {
    const auto pass = [&](const char* name, const char* code) {
        rr::ShaderSource s;
        s.name = name;
        s.mode = rr::ShaderMode::Pass;
        s.code = code;
        ok(materials.compile(s));
    };
    pass("tone_copy", "float4 effect(float2 uv) { return source(uv); }\n");
    pass("tone_invert", "float4 effect(float2 uv) { return float4(1.0 - source(uv).rgb, 1); }\n");
    pass("tone_nothing", "float4 effect(float2 uv) { if (uv.x > -1.0) discard; return float4(1, 0, 1, 1); }\n");
    pass("tone_veil", "float4 effect(float2 uv) { return float4(1, 1, 1, 0.5); }\n");
    for (const auto& [name, code] : {std::pair{"tone_copy_effect", "float4 effect(float2 uv) { return source(uv); }\n"},
                                     std::pair{"tone_half_a", "float4 effect(float2 uv) { return source(uv) * 0.5; }\n"},
                                     std::pair{"tone_half_b", "float4 effect(float2 uv) { return source(uv) * 0.5; }\n"},
                                     std::pair{"tone_half_c", "float4 effect(float2 uv) { return source(uv) * 0.5; }\n"},
                                     std::pair{"tone_half_d", "float4 effect(float2 uv) { return source(uv) * 0.5; }\n"},
                                     std::pair{"tone_invert_effect", "float4 effect(float2 uv) { return float4(1.0 - source(uv).rgb, 1); }\n"}}) {
        rr::EffectSource effect;
        effect.name = name;
        effect.code = code;
        ok(materials.compile(effect));
    }
    Pair pair{device, materials, {}};
    testBackground(pair, {13 / 255.f, 18 / 255.f, 25 / 255.f, 1}, {13, 18, 25});
    testBackground(pair, {2 / 255.f, 128 / 255.f, 1, 1}, {2, 128, 255});
    testAfterPost(pair);
    testLinearClear(pair);
    testChain(pair);
    testCameras(device, materials);
}
