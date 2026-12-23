// A small scene, and pictures of it to compare: shared by the tests of antialiasing and of what is drawn along with it.
#pragma once
#include "RendererTestSupport.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>

using namespace renderertest;

namespace smoothingtest {
constexpr std::uint32_t W = 160, H = 96;
using Image = std::vector<std::uint8_t>;

inline float linear(std::uint8_t v) { return std::pow(v / 255.f, 2.2f); }
inline std::uint8_t encoded(float v) { return std::uint8_t(std::lround(255 * std::pow(std::clamp(v, 0.f, 1.f), 1 / 2.2f))); }

inline Image reduced(const Image& big, std::uint32_t n) {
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
inline double difference(const Image& a, const Image& b, std::uint32_t x0 = 0, std::uint32_t y0 = 0, std::uint32_t x1 = W, std::uint32_t y1 = H) {
    double sum = 0;
    for (auto y = y0; y < y1; ++y)
        for (auto x = x0; x < x1; ++x)
            for (int c = 0; c < 3; ++c) {
                const double d = double(a[(y * W + x) * 4 + c]) - b[(y * W + x) * 4 + c];
                sum += d * d;
            }
    return std::sqrt(sum / (3. * (x1 - x0) * (y1 - y0)));
}

struct Scene {
    Device& dev;
    r::Resources res;
    r::World world;
    rr::GpuDevice objects{dev};
    r::DeviceCache cache{objects};
    rr::Renderer renderer;
    r::MeshHandle quad;
    r::EntityHandle camera;
    std::uint64_t frames = 0;

    Scene(Device& d, rr::Materials& materials) : dev(d), renderer(d, objects, cache, materials) {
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

inline haniya::world::Quat turned(float angle) { return {0, 0, std::sin(angle / 2), std::cos(angle / 2)}; }

// Linear blending on the way to the target, as every smoothed picture has.
inline rr::Options blendedLinearly() {
    rr::Options o;
    o.atmosphere = bareAtm();
    o.atmosphere->toneMap = rr::ToneMap::None;
    return o;
}

inline rr::Options with(std::uint32_t samples, bool temporal, bool post) {
    auto o = blendedLinearly();
    o.antialias = {samples, temporal, post, false};
    return o;
}

// Tilted edges, a fan of far lines thinner than a pixel, and a masked and a blended surface.
inline void buildEdges(Scene& s) {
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

// Runs the tests on every adapter, with a device and shaders of its own.
inline int run(int argc, char** argv, const char* name, void (*tests)(Device&, rr::Materials&)) try {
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
        tests(*device, *materials);
        ok(device->waitIdle());
        ++tested;
    }
    CHECK(tested > 0);
    requireClean(*instance);
    std::cout << name << ": " << tested << " adapter(s) passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
}  // namespace smoothingtest
