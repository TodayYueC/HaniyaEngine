// Image-based lighting follows what the sky really reads, and stays smooth around small bright
// sources (linked into AtmosphereTests).
#include "RendererTestSupport.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>

using namespace renderertest;

namespace {

struct Mirror {
    r::World world;
    r::Resources resources;
    r::EntityHandle sun;
    rr::GpuDevice objects;
    r::DeviceCache cache;
    rr::Renderer renderer;
    std::uint64_t number = 0;

    // A metal pane seen by a wide perspective camera, so that a row of pixels sweeps the sky.
    Mirror(Device& device, rr::Materials& materials, float roughness)
        : objects(device), cache(objects), renderer(device, objects, cache, materials) {
        ok(r::install(world));
        auto tx = resources.begin();
        r::MaterialData metal;
        metal.baseColor = {1, 1, 1, 1};
        metal.metallic = 1;
        metal.roughness = roughness;
        const auto pane = makeInst(value(tx.mesh(makeQuad(20, 20), "pane")), value(tx.material(metal, "metal")));
        ok(tx.commit());
        ok(world.add(value(world.create()), pane));
        sun = value(world.create());
        ok(world.add(sun, r::Light{}));
        const auto camera = value(world.create());
        ok(world.setTransform(camera, {{0, 0, 3}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.fovY = 1.8f;
        ok(world.add(camera, lens));
    }
    std::vector<std::uint8_t> draw(Device& device, const rr::Options& options, rr::Stats& stats) {
        return renderImg(device, renderer, cache, world, resources, 128, 128, options, ++number, &stats);
    }
};

void compileSky(rr::Materials& materials, const char* name, const char* code) {
    rr::ShaderSource s;
    s.name = name;
    s.mode = rr::ShaderMode::Hooks;
    s.hooks = rr::ShaderHook::Sky;
    s.code = code;
    ok(materials.compile(s));
}

rr::Options lit() {
    rr::Options options;
    options.atmosphere = bareAtm();
    options.atmosphere->toneMap = rr::ToneMap::None;
    options.atmosphere->ibl.enabled = true;
    options.ambient = {0, 0, 0};
    return options;
}

// A custom sky reads the frame's first directional light, not the built-in sky's settings.
void customSkyKey(Device& device, rr::Materials& materials) {
    compileSky(materials, "ibl_sun_sky", "float3 sky(float3 dir, EnvContext env) { return env.sunColor * saturate(dot(dir, env.sunDir)); }\n");
    Mirror scene(device, materials, .5f);
    auto options = lit();
    options.skyShader = "ibl_sun_sky";
    options.atmosphere->ibl.envSize = options.atmosphere->ibl.prefilterSize = 32;
    options.atmosphere->ibl.irradianceSize = 16;
    options.atmosphere->sky.sunDirection = r::Vec3{0, 1, 0};
    options.atmosphere->sky.sunColor = r::Vec3{1, 1, 1};
    rr::Stats stats;
    scene.draw(device, options, stats);
    CHECK(stats.iblRebuilds == 1);
    options.atmosphere->sky.sunDirection = r::Vec3{1, 0, 0};
    options.atmosphere->sky.zenith = {1, 0, 0};
    options.atmosphere->sky.sunIntensity = 3;
    options.atmosphere->sky.mode = rr::SkyMode::Gradient;
    scene.draw(device, options, stats);
    CHECK(stats.iblRebuilds == 0);
    ok(scene.world.setTransform(scene.sun, {{}, haniya::base::axisAngle({1, 0, 0}, -.8f), {1, 1, 1}}));
    scene.draw(device, options, stats);
    CHECK(stats.iblRebuilds == 1);
    scene.world.find<r::Light>(scene.sun)->intensity = 2;
    scene.draw(device, options, stats);
    CHECK(stats.iblRebuilds == 1);
    scene.draw(device, options, stats);
    CHECK(stats.iblRebuilds == 0);
}

// A lamp covering a few texels of the environment gives one smooth lobe on a rough mirror. Too few
// unfiltered samples would scatter it into bright dots.
void smoothRoughReflection(Device& device, rr::Materials& materials) {
    compileSky(materials, "ibl_lamp_sky", "float3 sky(float3 dir, EnvContext env) { return dir.z > 0.9995 ? float3(120, 120, 120) : float3(0.02, 0.02, 0.02); }\n");
    Mirror scene(device, materials, .5f);
    ok(scene.world.destroy(scene.sun));
    auto options = lit();
    options.skyShader = "ibl_lamp_sky";
    rr::Stats stats;
    const auto image = scene.draw(device, options, stats);
    int peak = 0, reversals = 0;
    for (std::uint32_t y = 16; y < 112; y += 4)
        for (std::uint32_t x = 65; x < 126; ++x) {  // walking away from the lamp's reflection
            const int here = pixel(image, 128, x, y)[0], next = pixel(image, 128, x + 1, y)[0];
            peak = std::max(peak, here);
            reversals = std::max(reversals, next - here);
        }
    std::cout << "  rough mirror: peak " << peak << ", largest rise away from the lamp " << reversals << '\n';
    CHECK(peak > 60 && reversals <= 3);
}

// The disc leaves the reflections only when a light stands for that very sun: same direction and
// colour. Otherwise nothing else in the frame would show it.
void sunDiscInReflections(Device& device, rr::Materials& materials) {
    Mirror scene(device, materials, .1f);
    auto options = lit();
    auto& sky = options.atmosphere->sky;
    sky.mode = rr::SkyMode::RayleighMie;
    const float disc = sky.sunIntensity;
    rr::Stats stats;
    const auto draw = [&](float intensity) {
        sky.sunIntensity = intensity;
        ++options.atmosphere->ibl.version;  // compares pictures, not cache hits
        return scene.draw(device, options, stats);
    };
    const auto centre = [&](float intensity) { return pixel(draw(intensity), 128, 64, 64); };

    // The sky takes its sun from the light, which gives the highlight: the disc adds nothing.
    const auto derived = draw(disc);
    CHECK(derived == draw(0));
    sky.sunDirection = r::Vec3{0, 0, 1};  // the same place, but no longer that light's
    CHECK(derived != draw(disc));

    // A faint light shining elsewhere does not stand for a sun set by hand.
    ok(scene.world.setTransform(scene.sun, {{}, haniya::base::axisAngle({1, 0, 0}, -1.5f), {1, 1, 1}}));
    scene.world.find<r::Light>(scene.sun)->intensity = .001f;
    sky.sunColor = r::Vec3{1, .94f, .82f};
    const auto withLight = centre(disc), discless = centre(0);
    CHECK(withLight[0] > discless[0] + 40);
    sky.sunIntensity = disc;
    scene.draw(device, options, stats);
    CHECK(stats.iblRebuilds == 1);  // the cache follows the disc it shows
    // A sun with only its colour set by hand is not that light's either.
    sky.sunDirection.reset();
    ok(scene.world.setTransform(scene.sun, {}));
    CHECK(draw(disc) != draw(0));

    ok(scene.world.destroy(scene.sun));
    sky.sunDirection = r::Vec3{0, 0, 1};
    CHECK(near(centre(disc), withLight, 2));
    std::cout << "  mirrored sun: " << int(withLight[0]) << ", without its disc " << int(discless[0]) << '\n';
}

}  // namespace

void runIblTests(Device& device, rr::Materials& materials) {
    std::string failed;
    for (auto test : {customSkyKey, smoothRoughReflection, sunDiscInReflections})
        try {
            test(device, materials);
        } catch (const std::exception& e) {
            failed += std::string("\n  ") + e.what();
        }
    if (!failed.empty()) throw std::runtime_error("image-based lighting" + failed);
}
