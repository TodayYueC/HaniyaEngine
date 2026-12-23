// What is drawn along with antialiasing: passes, outlines, the canvas, masks, several cameras and shadow settings.
#include "SmoothingTestSupport.hpp"

using namespace smoothingtest;

namespace {
// Canvas, passes with and without scene depth, a split scene, masks and offscreen views.
void testCompany(Device& dev, rr::Materials& materials) {
    rr::ShaderSource outline;
    outline.name = "smoothing_outline";
    outline.mode = rr::ShaderMode::Pass;
    outline.code = R"(
float4 effect(float2 uv) {
    float2 t = texel();
    float d = linearizeDepth(sceneDepth(uv));
    float edge = abs(linearizeDepth(sceneDepth(uv + float2(t.x, 0))) - d) + abs(linearizeDepth(sceneDepth(uv + float2(0, t.y))) - d);
    return edge > 0.5 ? float4(0, 0, 0, 1) : source(uv);
}
)";
    ok(materials.compile(outline));
    Scene s(dev, materials);
    buildEdges(s);
    r::MaterialData label;
    label.baseColor = {.2f, 1, .4f, 1};
    label.unlit = true;
    auto text = value(s.world.create());
    auto inst = makeInst(s.quad, s.material(label, "label"));
    ok(s.world.setTransform(text, {{0, .8f, 0}, turned(.1f), {1.1f, .2f, 1}}));
    ok(s.world.add(text, inst));
    ok(s.world.add(text, r::Canvas{}));

    const auto edge = [&](rr::Options o) {
        rr::RenderPassDesc p;
        p.name = "outline";
        p.kind = rr::PassKind::Graphics;
        p.slot = rr::PassSlot::BeforePost;
        p.shader = "smoothing_outline";
        p.textures["sceneColor"].target = "sceneColor";
        p.textures["sceneDepth"].target = "sceneDepth";
        o.pipeline.passes.push_back(p);
        return o;
    };
    // How much black the outline puts on the white square.
    const auto ink = [](const Image& i) {
        double sum = 0;
        for (std::uint32_t y = 28; y < 56; ++y)
            for (std::uint32_t x = 42; x < 68; ++x) sum += 1 - linear(i[(y * W + x) * 4 + 2]);
        return sum;
    };
    const auto canvasOnly = [&](const Image& i) {
        // The label's own pixels, away from its edges.
        Image out;
        for (std::uint32_t y = 6; y < 13; ++y)
            for (std::uint32_t x = 60; x < 100; ++x) out.insert(out.end(), &i[(y * W + x) * 4], &i[(y * W + x) * 4] + 4);
        return out;
    };
    const auto plain = s.draw(edge({}));
    const double bareInk = ink(s.draw(blendedLinearly()));
    for (auto [samples, temporal, post, scale] : {std::tuple{4u, false, false, 1.f}, {1u, true, false, 1.f}, {1u, false, true, 1.f},
                                                  {4u, true, true, 1.f}, {1u, false, false, .5f}, {4u, true, true, 1.5f}}) {
        auto o = edge(with(samples, temporal, post));
        o.renderScale = scale;
        Image image;
        for (int i = 0; i < (temporal ? 16 : 1); ++i) image = s.draw(o);
        CHECK(canvasOnly(image) == canvasOnly(plain));
        auto bare = o;
        bare.pipeline.passes.clear();
        Image without;
        for (int i = 0; i < (temporal ? 16 : 1); ++i) without = s.draw(bare);
        // A line one of its own pixels wide, on top of what the edges themselves darken. Averages are
        // taken on compressed brightness, which darkens a bright edge a little with or without a line.
        const double line = ink(plain) - bareInk, drawn = ink(image), expected = bareInk + line / scale;
        std::cout << "  outline " << samples << temporal << post << " x" << scale << " " << drawn << " of " << expected
                  << ", line " << drawn - ink(without) << " of " << line / scale << '\n';
        CHECK(std::abs(drawn - expected) < .1 * expected);
        CHECK(drawn - ink(without) > .4 * line / scale);
    }
    // The same passes drawn between opaque and blended surfaces.
    auto split = edge({});
    split.pipeline.passes[0].slot = rr::PassSlot::AfterOpaque;
    const auto splitPlain = s.draw(split);
    split.antialias.samples = 4;
    rr::Stats stats;
    const auto splitImage = s.draw(split, 1, {}, &stats);
    CHECK((stats.passes == std::vector<std::string>{"scene.opaque", "outline", "scene.restore", "scene.transparent", "present", "canvas"}));
    std::cout << "  split " << ink(splitImage) << " of " << ink(splitPlain) << '\n';
    CHECK(std::abs(ink(splitImage) - ink(splitPlain)) < .05 * ink(splitPlain));
}

void testMask(Device& dev, rr::Materials& materials) {
    Scene s(dev, materials);
    r::TextureData disc;
    disc.width = disc.height = 64;
    disc.pixels.resize(64 * 64 * 4, 255);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x)
            disc.pixels[(y * 64 + x) * 4 + 3] = std::uint8_t(std::clamp(140.f + 12 * (26 - std::hypot(x - 31.5f, y - 31.5f)), 0.f, 255.f));
    auto tx = s.res.begin();
    const auto texture = value(tx.texture(disc, "disc"));
    ok(tx.commit());
    r::MaterialData leaf;
    leaf.baseTexture = texture;
    leaf.unlit = true;
    leaf.alpha = r::AlphaMode::Mask;
    s.item(s.material(leaf, "leaf"), {{0, 0, 0}, turned(.2f), {3, 3, 1}});
    const auto truth = s.reference({});
    const double off = difference(s.draw({}), truth), on = difference(s.draw(with(4, false, false)), truth);
    std::cout << "  mask " << on << " off " << off << '\n';
    CHECK(on < .6 * off);
}

// A settled picture draws the same frame several times into one list. The blended surfaces of a second
// camera are sorted anew each time, while the draws recorded before still read the old order.
void testOneList(Device& dev, rr::Materials& materials) {
    const auto options = with(1, true, false);
    Scene apart(dev, materials), together(dev, materials);
    for (auto* s : {&apart, &together}) {
        buildEdges(*s);
        r::MaterialData water;
        water.baseColor = {.1f, .4f, .9f, .5f};
        water.unlit = true;
        water.alpha = r::AlphaMode::Blend;
        const auto m = s->material(water, "water");
        // Only the views after the first are sorted for themselves.
        const auto second = value(s->world.create());
        ok(s->world.setTransform(second, {{.3f, 0, 7}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.order = 1;
        ok(s->world.add(second, lens));
        for (int i = 0; i < 3; ++i) s->item(m, {{.4f * float(i), -.6f, 1.5f + .2f * float(i)}, turned(.2f), {.8f, .8f, 1}});
    }
    Image expected;
    for (int i = 0; i < 6; ++i) expected = apart.draw(options);
    const auto f = together.frame();
    ok(together.cache.prepare(*f));
    auto opt = options;
    opt.resources = &together.res;
    auto target = value(dev.createTexture({W, H, Format::RGBA8Unorm, RenderTarget | CopySource, "one list"}));
    auto list = dev.commands();
    for (int i = 0; i < 6; ++i) (void)value(together.renderer.draw(*f, list, target, opt));
    ok(dev.submit(std::move(list)));
    ok(dev.waitIdle());
    CHECK(value(dev.read(target)) == expected);
    dev.destroy(target);
    together.cache.complete(f->key.frame, together.res);
}

void testShadows(Device& dev, rr::Materials& materials) {
    Scene s(dev, materials);
    r::MaterialData ground;
    ground.baseColor = {.8f, .8f, .8f, 1};
    const auto m = s.material(ground, "ground");
    s.item(m, {{0, 0, 0}, {}, {20, 20, 1}});
    s.item(m, {{0, 0, 1}, {}, {1, 1, 1}});
    auto sun = value(s.world.create());
    r::Light light;
    light.kind = r::LightKind::Directional;
    light.castShadows = true;
    ok(s.world.setTransform(sun, {{0, 0, 0}, {std::sin(.3f), 0, 0, std::cos(.3f)}, {1, 1, 1}}));
    ok(s.world.add(sun, light));
    const auto shaded = [&](const Image& i) {
        int n = 0;
        for (std::size_t p = 0; p < i.size(); p += 4) n += i[p] < 170;
        return n;
    };
    rr::Options off;
    off.shadows = false;
    CHECK(shaded(s.draw(off)) == 0);
    const int three = shaded(s.draw({}));
    CHECK(three > 50);
    for (std::uint32_t cascades : {1u, 2u, 4u, 6u}) {
        rr::Options o;
        o.shadowCascades = cascades;
        o.shadowDistance = 12;  // or a single cascade is too coarse for a shadow this thin
        const int n = shaded(s.draw(o));
        std::cout << "  shadow " << cascades << " cascades " << n << " of " << three << '\n';
        CHECK(std::abs(n - three) < three / 4);
    }
    rr::Options near;
    near.shadowDistance = 3;  // the camera stands six units away
    CHECK(shaded(s.draw(near)) == 0);
    rr::Options biased;
    biased.shadowBias = 1;
    CHECK(shaded(s.draw(biased)) == 0);
    rr::Options wide;
    wide.shadowCascades = 4;
    wide.shadowSize = dev.adapter().maxTextureSize / 4 + 1;
    auto f = s.frame();
    ok(s.cache.prepare(*f));
    auto target = value(dev.createTexture({W, H, Format::RGBA8Unorm, RenderTarget, "wide"}));
    auto list = dev.commands();
    CHECK(codeOf(s.renderer.draw(*f, list, target, wide)) == ErrorCode::OutOfRange);
    dev.destroy(target);
}
}  // namespace

int main(int argc, char** argv) {
    return run(argc, argv, "SmoothingSceneTests", [](Device& device, rr::Materials& materials) {
        testCompany(device, materials);
        testMask(device, materials);
        testOneList(device, materials);
        testShadows(device, materials);
    });
}
