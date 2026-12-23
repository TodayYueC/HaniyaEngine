// M3-H: hooks that take over what the engine otherwise adds by itself.
#include "ShadingSupport.hpp"

namespace {
using namespace m2btest;

rr::ShaderSource hooked(std::string name, rr::ShaderHook hooks, std::string code) {
    rr::ShaderSource s;
    s.name = std::move(name);
    s.code = std::move(code);
    s.mode = rr::ShaderMode::Hooks;
    s.hooks = hooks;
    return s;
}

rr::Options atmosphere(r::Vec3 sky) {
    rr::Options o;
    o.ambient = {0.5f, 0.5f, 0.5f};
    rr::Atmosphere a;
    a.toneMap = rr::ToneMap::None;
    a.bloom.enabled = false;
    a.fog.enabled = false;
    a.sky.mode = rr::SkyMode::Gradient;
    a.sky.zenith = a.sky.horizon = a.sky.ground = sky;
    a.sky.sunColor = r::Vec3{0, 0, 0};
    o.atmosphere = a;
    return o;
}

bool close(std::array<std::uint8_t, 4> a, std::array<int, 3> b, int by = 2) {
    for (int i = 0; i < 3; ++i) if (std::abs(int(a[i]) - b[i]) > by) return false;
    return true;
}

// `ambient` decides everything that does not come from one of the lights.
void testAmbient(Device& dev, rr::Materials& materials) {
    using rr::ShaderHook;
    ok(materials.compile(hooked("none", ShaderHook::Ambient, "float3 ambient(Surface s, AmbientContext ctx) { return float3(0, 0, 0); }")));
    ok(materials.compile(hooked("same", ShaderHook::Ambient, "float3 ambient(Surface s, AmbientContext ctx) { return standardAmbient(s, ctx); }")));
    ok(materials.compile(hooked("flat", ShaderHook::Ambient | ShaderHook::Light, R"(
float3 ambient(Surface s, AmbientContext ctx) { return s.albedo.rgb; }
float3 light(Surface s, LightSample l, LightContext ctx) { return float3(0, 0, 0); })")));
    ok(materials.compile(hooked("around", ShaderHook::Ambient, "float3 ambient(Surface s, AmbientContext ctx) { return sampleIrradiance(s.normal, ctx); }")));

    r::World w;
    ok(r::install(w));
    r::Resources res;
    auto tx = res.begin();
    const auto quad = value(tx.mesh(makeQuad(0.9f), "quad"));
    const char* shaders[] = {"", "none", "flat", "around", "same"};  // The first and the last mirror each other.
    for (int i = 0; i < 5; ++i) {
        r::MaterialData m;
        m.baseColor = {0.5f, 0.25f, 1.0f, 1.0f};
        m.roughness = 0.4f;
        m.shader = shaders[i];
        const auto e = value(w.create());
        ok(w.setTransform(e, {{float(i) * 2 - 4, 0, 0}, {}, {1, 1, 1}}));
        ok(w.add(e, makeInst(quad, value(tx.material(m, "m" + std::to_string(i))))));
    }
    ok(tx.commit());
    const auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 0, 5}, {}, {1, 1, 1}}));
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 2;
    ok(w.add(cam, lens));

    std::uint64_t frame = 0;
    const auto colours = [&](const rr::Options& o) {
        const auto d = renderFrame(dev, materials, w, res, 160, 32, o, ++frame);
        CHECK(d.stats.fallbacks.empty());
        std::array<std::array<std::uint8_t, 4>, 5> out;
        for (int i = 0; i < 5; ++i) out[i] = pxAt(d.rgba, 160, 16 + 32 * i, 16);
        return out;
    };
    rr::Options plain;
    plain.ambient = {0.5f, 0.5f, 0.5f};
    const auto uniform = colours(plain);
    const auto green = colours(atmosphere({0.0f, 0.8f, 0.0f})), red = colours(atmosphere({0.8f, 0.0f, 0.0f}));
    // Linear 0.5, 0.25 and 1, as every target of this kind shows them.
    const std::array<int, 3> own{186, 136, 255};
    for (const auto* seen : {&uniform, &green, &red}) {
        CHECK((*seen)[0] == (*seen)[4]);          // The engine's own, on request.
        CHECK(close((*seen)[1], {0, 0, 0}));       // Nothing at all, whatever the sky is.
        CHECK(close((*seen)[2], own));             // Flat colours, whatever the sky is.
    }
    CHECK(close(uniform[3], {186, 186, 186}));
    CHECK(green[3][1] > 200 && green[3][0] < 8 && red[3][0] > 200 && red[3][1] < 8);
    CHECK(green[0] != red[0]);

    // The lights still reach a surface that only replaces its surroundings.
    const auto sun = value(w.create());
    ok(w.setTransform(sun, {{0, 0, 10}, {}, {1, 1, 1}}));
    r::Light light;
    light.kind = r::LightKind::Directional;
    ok(w.add(sun, light));
    const auto lit = colours(atmosphere({0.0f, 0.8f, 0.0f}));
    CHECK(lit[1][2] > 100 && lit[0] == lit[4] && close(lit[2], own));
}
}  // namespace

int main(int argc, char** argv) { return m2btest::onEveryAdapter("OpenShadingTests", argc, argv, [](Device& dev, rr::Materials& materials) { testAmbient(dev, materials); }); }
