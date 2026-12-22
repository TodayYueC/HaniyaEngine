// Filtering a viewer would notice: shadow edges and the end of the shadow range change gradually,
// and textures stay sharp at a grazing angle (linked into AtmosphereTests).
#include "RendererTestSupport.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>

using namespace renderertest;

namespace {
constexpr std::uint32_t size = 256;

struct Ground {
    r::World world;
    r::Resources resources;
    r::MeshHandle quad;
    r::MaterialHandle material;

    Ground() {
        ok(r::install(world));
        auto tx = resources.begin();
        quad = value(tx.mesh(makeQuad(.5f, .5f), "quad"));
        r::MaterialData white;
        white.baseColor = {.8f, .8f, .8f, 1};
        white.roughness = 1;
        material = value(tx.material(white, "white"));
        ok(tx.commit());
        const auto sun = value(world.create());
        ok(world.setTransform(sun, {{}, down(), {1, 1, 1}}));
        r::Light light;
        light.castShadows = true;
        ok(world.add(sun, light));
    }
    static haniya::base::Quat down() { return haniya::base::axisAngle({1, 0, 0}, -1.5707963f); }
    void pane(r::Vec3 at, r::Vec3 scale) {  // lying flat, facing up
        const auto e = value(world.create());
        ok(world.setTransform(e, {at, down(), scale}));
        ok(world.add(e, makeInst(quad, material)));
    }
    void camera(r::Vec3 at, haniya::base::Quat rotation, r::Lens lens) {
        const auto e = value(world.create());
        ok(world.setTransform(e, {at, rotation, {1, 1, 1}}));
        ok(world.add(e, lens));
    }
    std::vector<std::uint8_t> draw(Device& device, rr::Materials& materials, const rr::Options& options) {
        rr::GpuDevice objects(device);
        r::DeviceCache cache(objects);
        rr::Renderer renderer(device, objects, cache, materials);
        return renderImg(device, renderer, cache, world, resources, size, size, options, 1);
    }
};

// Large shadow texels: the edge is a ramp between them, not a staircase.
void smoothEdge(Device& device, rr::Materials& materials) {
    Ground scene;
    scene.pane({0, 0, 0}, {40, 40, 1});
    scene.pane({-5, 1, 0}, {10, 10, 1});  // shadows x < 0
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 2;
    lens.layers = 1;
    scene.camera({0, .5f, 0}, Ground::down(), lens);
    rr::Options options;
    options.shadowSize = 64;  // one texel spans about six pixels
    options.shadowDistance = 8;
    const auto image = scene.draw(device, materials, options);
    int largest = 0;
    for (std::uint32_t x = 0; x + 1 < size; ++x)
        largest = std::max(largest, std::abs(pixel(image, size, x + 1, 128)[0] - pixel(image, size, x, 128)[0]));
    const int range = pixel(image, size, size - 2, 128)[0] - pixel(image, size, 1, 128)[0];
    std::cout << "  shadow edge: range " << range << ", largest step " << largest << '\n';
    CHECK(range > 60 && largest * 8 <= range);
}

// A roof covers the ground from near to far: where the cascades end, its shadow fades out.
void rangeFades(Device& device, rr::Materials& materials) {
    Ground scene;
    scene.pane({0, 0, -100}, {400, 400, 1});
    scene.pane({0, 60, -100}, {400, 400, 1});
    scene.camera({0, 40, 0}, haniya::base::axisAngle({1, 0, 0}, -.8f), {});
    rr::Options options;
    options.shadowDistance = 60;
    const auto image = scene.draw(device, materials, options);
    int largest = 0, low = 255, high = 0;
    for (std::uint32_t y = 0; y + 1 < size; ++y) {
        const int here = pixel(image, size, 128, y)[0], next = pixel(image, size, 128, y + 1)[0];
        largest = std::max(largest, std::abs(next - here));
        low = std::min(low, here);
        high = std::max(high, here);
    }
    std::cout << "  shadow range: from " << low << " to " << high << ", largest step " << largest << '\n';
    CHECK(high - low > 60 && largest * 4 <= high - low);
}

// Stripes running away from a camera close to the ground stay apart, although each pixel covers
// many texels along them.
void grazingTexture(Device& device, rr::Materials& materials) {
    Ground scene;
    r::TextureData stripes;
    stripes.width = stripes.height = 256;
    for (std::uint32_t i = 0; i < 256 * 256; ++i) {
        const std::uint8_t c = i / 4 % 2 ? 255 : 0;
        stripes.pixels.insert(stripes.pixels.end(), {c, c, c, 255});
    }
    r::MaterialData paint;
    paint.unlit = true;
    auto tx = scene.resources.begin();
    paint.baseTexture = value(tx.texture(stripes, "stripes"));
    scene.material = value(tx.material(paint, "stripes"));
    ok(tx.commit());
    scene.pane({0, 0, 0}, {40, 40, 1});
    scene.camera({0, 1, 19}, {}, {});
    const auto image = scene.draw(device, materials, {});
    int low = 255, high = 0;
    for (std::uint32_t x = 64; x < 192; ++x) {
        low = std::min<int>(low, pixel(image, size, x, 143)[0]);
        high = std::max<int>(high, pixel(image, size, x, 143)[0]);
    }
    std::cout << "  grazing stripes: from " << low << " to " << high << '\n';
    CHECK(high - low > 180);
}

}  // namespace

void runFilterTests(Device& device, rr::Materials& materials) {
    std::string failed;
    for (auto test : {smoothEdge, rangeFades, grazingTexture})
        try {
            test(device, materials);
        } catch (const std::exception& e) {
            failed += std::string("\n  ") + e.what();
        }
    if (!failed.empty()) throw std::runtime_error("filtering" + failed);
}
