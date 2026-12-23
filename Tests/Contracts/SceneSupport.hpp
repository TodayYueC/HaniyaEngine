#pragma once
// One picture of a few quads, for tests of shaders and passes.
#include "ShadingSupport.hpp"

namespace m2btest {
// What running it reports, empty when it runs.
template<class F> std::string refused(F run) {
    try {
        run();
    } catch (const std::exception& e) { return e.what(); }
    return {};
}
// A linear value as the 8-bit target holds it.
inline int shown(float v) { return int(std::lround(255 * std::pow(v, 1 / 2.2f))); }

// Cameras and materials of one picture, 32x32 and two units high.
struct Scene {
    r::World world;
    r::Resources resources;
    r::Resources::Transaction tx = resources.begin();
    rr::Options options;
    std::uint64_t frames = 0;
    int count = 0;

    Scene() {
        ok(r::install(world));
        const auto cam = value(world.create());
        ok(world.setTransform(cam, {{0, 0, 5}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.orthographic = true;
        lens.height = 2;
        ok(world.add(cam, lens));
        options.resources = &resources;
        options.clear = {0, 0, 0, 1};
    }
    static r::MaterialData plain(r::Color color) {
        r::MaterialData m;
        m.unlit = true;
        m.baseColor = color;
        return m;
    }
    r::MaterialHandle quad(r::MaterialData m, float half, float z, float x = 0) {
        const auto e = value(world.create());
        const auto name = std::to_string(++count);
        const auto material = value(tx.material(m, "m" + name));
        ok(world.setTransform(e, {{x, 0, z}, {}, {1, 1, 1}}));
        ok(world.add(e, makeInst(value(tx.mesh(makeQuad(half), "q" + name)), material)));
        return material;
    }
    std::vector<std::uint8_t> draw(Device& dev, rr::Materials& materials) {
        if (!frames) ok(tx.commit());
        auto drawn = renderFrame(dev, materials, world, resources, 32, 32, options, ++frames);
        CHECK(drawn.stats.fallbacks.empty());
        return std::move(drawn.rgba);
    }
    std::string refusal(Device& dev, rr::Materials& materials) {
        return refused([&] { draw(dev, materials); });
    }
};

inline bool is(const std::vector<std::uint8_t>& rgba, std::uint32_t x, std::uint32_t y, std::array<int, 3> want, int tolerance = 2) {
    const auto p = pxAt(rgba, 32, x, y);
    for (int i = 0; i < 3; ++i)
        if (std::abs(int(p[i]) - want[i]) > tolerance) {
            std::cerr << "  " << x << ',' << y << " is " << int(p[0]) << ' ' << int(p[1]) << ' ' << int(p[2]) << ", expected " << want[0] << ' ' << want[1] << ' ' << want[2] << '\n';
            return false;
        }
    return true;
}

inline rr::ShaderSource passShader(std::string name, std::string code, std::vector<r::ShaderOutput> outputs = {}, std::vector<r::ShaderTexture> textures = {}) {
    rr::ShaderSource s;
    s.name = std::move(name);
    s.code = std::move(code);
    s.mode = rr::ShaderMode::Pass;
    s.outputs = std::move(outputs);
    s.textures = std::move(textures);
    return s;
}

inline rr::RenderPassDesc pass(std::string name, std::string shader, rr::PassSlot slot = rr::PassSlot::AfterTransparent) {
    rr::RenderPassDesc p;
    p.name = std::move(name);
    p.shader = std::move(shader);
    p.slot = slot;
    return p;
}

inline rr::RenderTargetDesc target(std::string name, r::PixelFormat format, std::uint32_t size = 32) {
    rr::RenderTargetDesc t;
    t.name = std::move(name);
    t.format = format;
    t.width = t.height = size;
    return t;
}
}  // namespace m2btest
