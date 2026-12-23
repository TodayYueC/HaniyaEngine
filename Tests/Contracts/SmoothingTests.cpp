// Antialiasing, render scale and shadow settings against pictures drawn at eight times the size and
// averaged, which is what a smooth edge should look like.
#include "RendererTestSupport.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>

using namespace renderertest;

namespace {
constexpr std::uint32_t W = 160, H = 96;
using Image = std::vector<std::uint8_t>;

float linear(std::uint8_t v) { return std::pow(v / 255.f, 2.2f); }
std::uint8_t encoded(float v) { return std::uint8_t(std::lround(255 * std::pow(std::clamp(v, 0.f, 1.f), 1 / 2.2f))); }

Image reduced(const Image& big, std::uint32_t n) {
    Image out(std::size_t{W} * H * 4);
    for (std::uint32_t y = 0; y < H; ++y)
        for (std::uint32_t x = 0; x < W; ++x)
            for (int c = 0; c < 4; ++c) {
                float sum = 0;
                for (std::uint32_t j = 0; j < n; ++j)
                    for (std::uint32_t i = 0; i < n; ++i) sum += linear(big[((y * n + j) * W * n + x * n + i) * 4 + c]);
                out[(y * W + x) * 4 + c] = encoded(sum / float(n * n));
            }
    return out;
}

// Root mean square difference of the colours inside a rectangle, in 8-bit steps.
double difference(const Image& a, const Image& b, std::uint32_t x0 = 0, std::uint32_t y0 = 0, std::uint32_t x1 = W, std::uint32_t y1 = H) {
    double sum = 0;
    for (auto y = y0; y < y1; ++y)
        for (auto x = x0; x < x1; ++x)
            for (int c = 0; c < 3; ++c) {
                const double d = double(a[(y * W + x) * 4 + c]) - b[(y * W + x) * 4 + c];
                sum += d * d;
            }
    return std::sqrt(sum / (3. * (x1 - x0) * (y1 - y0)));
}

struct Stage {
    Device& dev;
    r::Resources res;
    r::World world;
    rr::GpuDevice objects{dev};
    r::DeviceCache cache{objects};
    rr::Renderer renderer;
    r::MeshHandle quad;
    r::EntityHandle camera;
    std::uint64_t frames = 0;

    Stage(Device& d, rr::Materials& materials) : dev(d), renderer(d, objects, cache, materials) {
        auto tx = res.begin();
        quad = value(tx.mesh(makeQuad(.5f, .5f), "quad"));
        ok(tx.commit());
        ok(r::install(world));
        camera = value(world.create());
        ok(world.setTransform(camera, {{0, 0, 6}, {}, {1, 1, 1}}));
        ok(world.add(camera, r::Lens{}));
    }
    r::MaterialHandle material(const r::MaterialData& data, const char* name) {
        auto tx = res.begin();
        auto m = value(tx.material(data, name));
        ok(tx.commit());
        return m;
    }
    r::MaterialHandle colour(r::Color c, const char* name) {
        r::MaterialData m;
        m.baseColor = c;
        m.unlit = true;
        return material(m, name);
    }
    r::EntityHandle item(r::MaterialHandle m, haniya::world::Transform t) {
        auto e = value(world.create());
        ok(world.setTransform(e, t));
        ok(world.add(e, makeInst(quad, m)));
        return e;
    }
    std::shared_ptr<r::Frame> frame() { return std::make_shared<r::Frame>(*value(r::extract(world, res, ++frames))); }
    Image draw(const rr::Options& options, std::uint32_t scale = 1, const std::shared_ptr<r::Frame>& given = {}, rr::Stats* stats = nullptr) {
        const auto f = given ? given : frame();
        auto opt = options;
        opt.resources = &res;
        ok(cache.prepare(*f));
        auto target = value(dev.createTexture({W * scale, H * scale, Format::RGBA8Unorm, RenderTarget | CopySource, "smoothing"}));
        auto list = dev.commands();
        const auto drawn = value(renderer.draw(*f, list, target, opt));
        if (stats) *stats = drawn;
        ok(dev.submit(std::move(list)));
        ok(dev.waitIdle());
        auto image = value(dev.read(target));
        dev.destroy(target);
        cache.complete(f->key.frame, res);
        return image;
    }
    Image reference(rr::Options options) {
        options.antialias = {};
        options.renderScale = 1;
        return reduced(draw(options, 8), 8);
    }
    std::vector<std::uint8_t> ids(const rr::Options& options) {
        const auto f = frame();
        ok(cache.prepare(*f));
        auto target = value(dev.createTexture({W, H, Format::R32Uint, RenderTarget | CopySource, "ids"}));
        auto list = dev.commands();
        (void)value(renderer.drawIds(*f, list, target, options));
        ok(dev.submit(std::move(list)));
        ok(dev.waitIdle());
        auto image = value(dev.read(target));
        dev.destroy(target);
        cache.complete(f->key.frame, res);
        return image;
    }
};

haniya::world::Quat turned(float angle) { return {0, 0, std::sin(angle / 2), std::cos(angle / 2)}; }

// Linear blending on the way to the target, as every smoothed picture has.
rr::Options blendedLinearly() {
    rr::Options o;
    o.atmosphere = bareAtm();
    o.atmosphere->toneMap = rr::ToneMap::None;
    return o;
}

rr::Options with(std::uint32_t samples, bool temporal, bool post) {
    auto o = blendedLinearly();
    o.antialias = {samples, temporal, post, false};
    return o;
}

// Tilted edges, a fan of far lines thinner than a pixel, and a masked and a blended surface.
void buildEdges(Stage& s) {
    const auto white = s.colour({.95f, .95f, .9f, 1}, "white"), dark = s.colour({.05f, .1f, .2f, 1}, "dark");
    s.item(white, {{-1.8f, .4f, 0}, turned(.3f), {1.6f, 1.6f, 1}});
    s.item(dark, {{-1.6f, .2f, .5f}, turned(-.2f), {.6f, 1.4f, 1}});
    for (int i = 0; i < 7; ++i)
        s.item(white, {{1.6f, -1.2f + .4f * float(i), -2}, turned(.05f + .12f * float(i)), {2.6f, .035f, 1}});
    r::MaterialData glass;
    glass.baseColor = {.9f, .2f, .1f, .5f};
    glass.unlit = true;
    glass.alpha = r::AlphaMode::Blend;
    s.item(s.material(glass, "glass"), {{.2f, -.9f, 1}, turned(.5f), {.9f, .9f, 1}});
}

void testEdges(Device& dev, rr::Materials& materials) {
    Stage s(dev, materials);
    buildEdges(s);
    const auto truth = s.reference(blendedLinearly());
    const auto plain = s.draw(blendedLinearly()), direct = s.draw({});
    // Of the whole picture, and of the left part, where every surface is wider than a pixel.
    struct Error { std::string name; double all, wide; };
    std::vector<Error> errors;
    const auto add = [&](std::string name, const Image& image) {
        errors.push_back({std::move(name), difference(image, truth), difference(image, truth, 30, 20, 75, 70)});
        std::cout << "  edges " << errors.back().name << " " << errors.back().all << " wide " << errors.back().wide << '\n';
    };
    add("off", plain);
    const auto counts = dev.adapter().sampleCounts;
    for (std::uint32_t n : {2u, 4u, 8u}) {
        if (!(counts & n)) {
            rr::Options o = with(n, false, false);
            auto f = s.frame();
            auto target = value(dev.createTexture({W, H, Format::RGBA8Unorm, RenderTarget, "unsupported"}));
            ok(s.cache.prepare(*f));
            auto list = dev.commands();
            CHECK(codeOf(s.renderer.draw(*f, list, target, o)) == ErrorCode::GpuFeature);
            dev.destroy(target);
            continue;
        }
        rr::Stats stats;
        add("msaa" + std::to_string(n), s.draw(with(n, false, false), 1, {}, &stats));
        CHECK((stats.passes == std::vector<std::string>{"scene", "tonemap"}));
    }
    add("post", s.draw(with(1, false, true)));
    Image image;
    for (int i = 0; i < 16; ++i) image = s.draw(with(1, true, false));
    add("temporal", image);
    for (int i = 0; i < 16; ++i) image = s.draw(with(4, true, true));
    add("all", image);
    auto large = blendedLinearly();
    large.renderScale = 2;
    add("scale2", s.draw(large));
    const auto& off = errors[0];
    const auto of = [&](const char* name) { return *std::find_if(errors.begin(), errors.end(), [&](auto& e) { return e.name == name; }); };
    CHECK(of("msaa4").all < .5 * off.all && of("msaa4").wide < .5 * off.wide);
    CHECK(of("post").all < off.all && of("post").wide < .75 * off.wide);
    CHECK(of("temporal").all < .7 * off.all && of("temporal").wide < .5 * off.wide);
    CHECK(of("all").all < .7 * off.all && of("all").wide < .5 * off.wide);
    CHECK(of("scale2").all < .7 * off.all && of("scale2").wide < .7 * off.wide);
    // Turning everything off again gives exactly the picture from before.
    CHECK(s.draw({}) == direct);
    CHECK(s.ids(with(4, true, true)) == s.ids({}));
    auto scaled = with(1, false, false);
    scaled.renderScale = .5f;
    CHECK(s.ids(scaled) == s.ids({}));
    CHECK(codeOf([&] {
        auto f = s.frame();
        ok(s.cache.prepare(*f));
        auto target = value(dev.createTexture({W, H, Format::RGBA8Unorm, RenderTarget, "bad"}));
        auto list = dev.commands();
        auto drawn = s.renderer.draw(*f, list, target, with(3, false, false));
        dev.destroy(target);
        return drawn;
    }()) == ErrorCode::GpuFeature);
}

// Things that move leave no trail, whether their transform, their vertex hook or the camera moves,
// and what jumps or cuts starts clean.
void testMotion(Device& dev, rr::Materials& materials) {
    rr::ShaderSource wave;
    wave.name = "smoothing_wave";
    wave.mode = rr::ShaderMode::Hooks;
    wave.hooks = rr::ShaderHook::Vertex;
    wave.uniforms = {{"offset", r::UniformType::Float}};
    wave.code = "void vertex(inout VertexInput v, DrawContext ctx) { v.position.x += u.offset + ctx.time; }\n";
    ok(materials.compile(wave));
    const auto run = [&](const char* name, double limit, bool hook, auto&& advance) {
        Stage s(dev, materials);
        const auto back = s.colour({.1f, .25f, .45f, 1}, "back"), stripes = s.colour({.2f, .5f, .3f, 1}, "stripes");
        s.item(back, {{0, 0, -4}, {}, {30, 30, 1}});
        for (int i = -4; i <= 4; ++i) s.item(stripes, {{float(i), 0, -3.9f}, turned(.1f), {.3f, 30, 1}});
        r::MaterialData bright;
        bright.baseColor = {1, .9f, .3f, 1};
        bright.unlit = true;
        if (hook) {
            bright.shader = "smoothing_wave";
            bright.uniforms["offset"] = r::UniformValue::fromFloat(0);
        }
        const auto material = s.material(bright, "bright");
        const auto mover = s.item(material, {{-2, 0, 0}, turned(.2f), {1, 1, 1}});
        auto options = with(1, true, false);
        rr::Stats stats;
        Image image;
        std::shared_ptr<r::Frame> f;
        for (int i = 0; i < 12; ++i) {
            f = s.frame();
            advance(s, mover, material, i, options, *f);
            image = s.draw(options, 1, f, &stats);
        }
        const auto truth = [&] {
            auto o = options;
            o.antialias = {};
            return reduced(s.draw(o, 8, f), 8);
        }();
        auto o = options;
        o.antialias = {};
        const double off = difference(s.draw(o, 1, f), truth), error = difference(image, truth);
        std::cout << "  motion " << name << " " << error << " off " << off << (std::count(stats.passes.begin(), stats.passes.end(), "motion") ? " motion pass" : "") << '\n';
        CHECK(error < limit * off);
    };
    const auto moveTo = [](Stage& s, r::EntityHandle e, float x) { ok(s.world.setTransform(e, {{x, 0, 0}, turned(.2f), {1, 1, 1}})); };
    run("transform", 1., false, [&](Stage& s, auto mover, auto, int i, auto&, r::Frame& f) {
        moveTo(s, mover, -2 + .25f * float(i));
        f = *s.frame();
    });
    run("time hook", 1., true, [&](Stage&, auto, auto, int i, rr::Options& o, r::Frame&) { o.time = .25f * float(i); });
    run("uniform hook", 1., true, [&](Stage& s, auto, auto material, int i, auto&, r::Frame& f) {
        auto tx = s.res.begin();
        r::MaterialData m;
        m.baseColor = {1, .9f, .3f, 1};
        m.unlit = true;
        m.shader = "smoothing_wave";
        m.uniforms["offset"] = r::UniformValue::fromFloat(.25f * float(i));
        ok(tx.replace(material, m));
        ok(tx.commit());
        f = *s.frame();
    });
    run("camera", 1., false, [&](Stage& s, auto, auto, int i, auto&, r::Frame& f) {
        ok(s.world.setTransform(s.camera, {{.2f * float(i), 0, 6}, {}, {1, 1, 1}}));
        f = *s.frame();
    });
    run("jump", 1.3, false, [&](Stage& s, auto mover, auto, int i, auto&, r::Frame& f) {
        moveTo(s, mover, i < 11 ? -2.f : 2.f);
        f = *s.frame();
        if (i == 11)
            for (std::uint32_t k = 0; k < f.items.size(); ++k)
                if (f.items[k].entity == mover) f.jumps.push_back(k);
    });
    run("cut", 1.3, false, [&](Stage& s, auto, auto, int i, auto&, r::Frame& f) {
        ok(s.world.setTransform(s.camera, {{i < 11 ? 0.f : 3.f, 0, 6}, {}, {1, 1, 1}}));
        f = *s.frame();
        f.cut = i == 11;
    });
}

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
    Stage s(dev, materials);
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
    Stage s(dev, materials);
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

void testShadows(Device& dev, rr::Materials& materials) {
    Stage s(dev, materials);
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

int main(int argc, char** argv) try {
    std::cout << std::unitbuf;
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
        testEdges(*device, *materials);
        testMask(*device, *materials);
        testMotion(*device, *materials);
        testCompany(*device, *materials);
        testShadows(*device, *materials);
        ok(device->waitIdle());
        ++tested;
    }
    CHECK(tested > 0);
    requireClean(*instance);
    std::cout << "SmoothingTests: " << tested << " adapter(s) passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
