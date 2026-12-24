// Lenses with a matrix of their own, and lights that reach some layers only.
#include "SceneSupport.hpp"

#include <haniya/render/Projection.hpp>

using namespace m2btest;

namespace {
constexpr std::uint32_t size = 64;

// Three panes at different depths under a grid of point lights, seen from the origin.
struct Lit {
    r::World world;
    r::Resources resources;
    rr::Options options;
    r::EntityHandle camera, sun;
    std::array<r::EntityHandle, 3> panes;
    std::uint64_t frames = 0;

    explicit Lit(bool points = true) {
        ok(r::install(world));
        camera = value(world.create());
        ok(world.setTransform(camera, {}));
        ok(world.add(camera, r::Lens{.fovY = 1.2f, .nearPlane = .5f, .farPlane = 60}));
        auto tx = resources.begin();
        const auto pane = value(tx.mesh(makeQuad(1.5f), "pane"));
        r::MaterialData grey;
        grey.baseColor = {.8f, .8f, .8f, 1};
        grey.roughness = .5f;
        const auto material = value(tx.material(grey, "grey"));
        for (int i = 0; i < 3; ++i) {
            panes[i] = value(world.create());
            ok(world.setTransform(panes[i], {{-2.f + 2.f * i, .4f * i, -4.f - 3.f * i}, {}, {1, 1, 1}}));
            ok(world.add(panes[i], makeInst(pane, material)));
        }
        ok(tx.commit());
        for (int i = 0; points && i < 48; ++i) {
            const auto e = value(world.create());
            ok(world.setTransform(e, {{-4.f + 8.f * (i % 8) / 7, -2.f + 4.f * (i / 8 % 3) / 2, i < 24 ? -3.f : -8.f}, {}, {1, 1, 1}}));
            ok(world.add(e, r::Light{.kind = r::LightKind::Point, .color = {i % 3 ? .3f : 1.f, i % 2 ? .4f : 1.f, .6f}, .intensity = 1.5f, .range = 2}));
        }
        options.resources = &resources;
        options.clear = {0, 0, 0, 1};
        auto& air = options.atmosphere.emplace();
        air.sky.mode = r::SkyMode::None;
        air.ibl.enabled = air.bloom.enabled = false;
        options.ambient = {0, 0, 0};
    }
    r::Lens& lens() { return *world.find<r::Lens>(camera); }
    Drawn draw(Device& dev, rr::Materials& materials) { return renderFrame(dev, materials, world, resources, size, size, options, ++frames); }
};

// As a lens takes it: column by column.
r::Matrix4 columns(const r::Matrix4& rows) {
    r::Matrix4 out;
    for (int i = 0; i < 16; ++i) out[i] = rows[i % 4 * 4 + i / 4];
    return out;
}
int furthest(const Drawn& a, const Drawn& b) {
    int most = 0;
    for (std::size_t i = 0; i < a.rgba.size(); ++i) most = std::max(most, std::abs(int(a.rgba[i]) - int(b.rgba[i])));
    return most;
}
int brightest(const Drawn& a) {
    int most = 0;
    for (std::size_t i = 0; i < a.rgba.size(); ++i)
        if (i % 4 != 3) most = std::max(most, int(a.rgba[i]));
    return most;
}

// What a ray meets is what was drawn there.
void checkPicking(const Lit& scene, const Drawn& drawn) {
    const auto frame = value(r::extract(const_cast<r::World&>(scene.world), scene.resources, 1));
    int differ = 0, hits = 0;
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x) {
            const auto hit = frame->pick(0, 2 * (x + .5f) / size - 1, 1 - 2 * (y + .5f) / size, 1);
            const auto* h = std::get_if<r::Hit>(&hit);
            hits += h != nullptr;
            differ += (h ? h->pick : 0u) != drawn.ids[y * size + x];
        }
    CHECK(hits > 100);
    CHECK(differ <= 4);  // Pixels whose centre lies on an edge.
}

void testProjection(Device& dev, rr::Materials& materials) {
    // The matrix a lens has anyway changes nothing.
    for (const bool flat : {false, true}) {
        Lit scene;
        scene.lens().orthographic = flat;
        scene.lens().height = 6;
        const auto usual = scene.draw(dev, materials);
        CHECK(brightest(usual) > 60);
        checkPicking(scene, usual);
        scene.lens().projection = columns(r::projectionOf(scene.lens(), 1));
        const auto own = scene.draw(dev, materials);
        CHECK(furthest(usual, own) <= 1);
        checkPicking(scene, own);
    }
    // A frustum to one side is a piece of a wider picture: its left half, here twice as large in x.
    {
        Lit scene;
        auto p = r::projectionOf(scene.lens(), 1);
        p[0] *= 2, p[2] = -1;  // ndc = 2 * (x / -z) + 1
        scene.lens().projection = columns(p);
        const auto half = scene.draw(dev, materials);
        checkPicking(scene, half);
        CHECK(brightest(half) > 60);
        // Turned back into one that no tile of the picture is a box for, all lights are asked instead: the same light.
        auto sheared = p;
        sheared[1] = 1e-7f;
        scene.lens().projection = columns(sheared);
        CHECK(furthest(half, scene.draw(dev, materials)) <= 1);
    }
    // A near plane that cuts across the view hides what lies before it and nothing else.
    {
        Lit scene;
        const auto whole = scene.draw(dev, materials);
        auto p = r::projectionOf(scene.lens(), 1);
        // Depth is 0 on the plane x = -0.5: everything to its left is cut away.
        p[8] = 1e-2f, p[9] = 0, p[10] = 0, p[11] = .5e-2f;
        scene.lens().projection = columns(p);
        const auto cut = scene.draw(dev, materials);
        int kept = 0, gone = 0;
        for (std::size_t i = 0; i < cut.ids.size(); ++i) {
            if (cut.ids[i] && cut.ids[i] == whole.ids[i]) ++kept;
            if (!cut.ids[i] && whole.ids[i]) ++gone;
        }
        CHECK(kept > 100);
        CHECK(gone > 100);
    }
    r::Lens broken;
    broken.projection = r::Matrix4{};
    CHECK(r::validate(broken).has_value());
    broken.projection = columns(r::projectionOf(r::Lens{}, 1));
    CHECK(!r::validate(broken));
    (*broken.projection)[0] = NAN;
    CHECK(r::validate(broken).has_value());
}

void testLayers(Device& dev, rr::Materials& materials) {
    // Panes on layers 1, 2 and 4; a light for the second alone.
    for (const auto kind : {r::LightKind::Directional, r::LightKind::Point}) {
        Lit scene(false);
        for (int i = 0; i < 3; ++i) scene.world.find<r::MeshInstance>(scene.panes[i])->layers = 1u << i;
        const auto lamp = value(scene.world.create());
        ok(scene.world.setTransform(lamp, {{0, 0, 0}, {}, {1, 1, 1}}));
        ok(scene.world.add(lamp, r::Light{.kind = kind, .intensity = 40, .range = 100, .layers = 2}));
        const auto drawn = scene.draw(dev, materials);
        // Pixels on an edge show something of both sides, so the average of each pane counts.
        std::array<float, 4> lit{}, pixels{};
        for (std::size_t i = 0; i < drawn.ids.size(); ++i) lit[drawn.ids[i]] += drawn.rgba[i * 4], ++pixels[drawn.ids[i]];
        const auto frame = value(r::extract(scene.world, scene.resources, 1));
        for (std::uint32_t pick = 1; pick <= 3; ++pick) CHECK((lit[pick] > 60 * pixels[pick]) == (frame->item(pick)->entity == scene.panes[1]));
    }
    // Something before the light throws no shadow when the light does not reach it.
    const auto shadowed = [&](std::uint32_t blocker) {
        Lit scene(false);
        ok(scene.world.setTransform(scene.panes[0], {{0, 0, 3}, {}, {1, 1, 1}}));   // Behind the camera, before the light.
        ok(scene.world.setTransform(scene.panes[1], {{0, 0, -4}, {}, {1, 1, 1}}));
        ok(scene.world.setTransform(scene.panes[2], {{0, 50, 0}, {}, {1, 1, 1}}));
        scene.world.find<r::MeshInstance>(scene.panes[0])->layers = blocker;
        const auto sun = value(scene.world.create());
        ok(scene.world.setTransform(sun, {}));
        ok(scene.world.add(sun, r::Light{.intensity = 3, .castShadows = true, .layers = 1}));
        return int(scene.draw(dev, materials).rgba[(size / 2 * size + size / 2) * 4]);
    };
    CHECK(shadowed(1) < 20);
    CHECK(shadowed(2) > 100);
}

// The middle of a pane that faces a lamp at each distance, as a fraction of what a light of strength 1 gives.
void testNatural(Device& dev, rr::Materials& materials) {
    const auto middle = [&](float distance, r::Light light) {
        Lit scene(false);
        for (int i = 0; i < 3; ++i) ok(scene.world.setTransform(scene.panes[i], {{i ? 100.f : 0.f, 0, -distance}, {}, {3, 3, 3}}));
        const auto lamp = value(scene.world.create());
        ok(scene.world.setTransform(lamp, {}));
        ok(scene.world.add(lamp, light));
        scene.options.atmosphere->toneMap = r::ToneMap::None;
        const auto drawn = scene.draw(dev, materials);
        const float v = drawn.rgba[(size / 2 * size + size / 2) * 4] / 255.f;
        return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
    };
    const float one = middle(4, {.kind = r::LightKind::Directional, .intensity = .5f});
    const auto lamp = [&](float distance, float range) { return middle(distance, {.kind = r::LightKind::Point, .intensity = 8, .range = range, .natural = true}); };
    CHECK(std::abs(lamp(4, 1000) / one - 1) < .03f);       // 8 at one metre is a half at four.
    CHECK(std::abs(lamp(8, 1000) / one - .25f) < .02f);    // Twice as far, a quarter.
    CHECK(std::abs(lamp(4, 5) / one - .3486f) < .03f);     // (1 - 0.8^4)^2 of it towards the end of its range,
    CHECK(lamp(8, 8) == 0);                                // where there is nothing left.
}

// A picture of two colours, close up and far away.
void testCrisp(Device& dev, rr::Materials& materials) {
    const auto seen = [&](r::Filter filter, float distance) {
        Lit scene(false);
        auto tx = scene.resources.begin();
        r::TextureData picture;
        picture.width = picture.height = 64, picture.filter = filter, picture.mipmaps = filter != r::Filter::Nearest;
        for (int i = 0; i < 64 * 64; ++i) {
            const std::uint8_t c = (i % 64 / (distance > 5 ? 1 : 32) + i / 64 / (distance > 5 ? 1 : 32)) % 2 ? 255 : 0;
            picture.pixels.insert(picture.pixels.end(), {c, c, c, 255});
        }
        r::MaterialData m;
        m.unlit = true, m.baseTexture = value(tx.texture(picture, "picture"));
        const auto material = value(tx.material(m, "picture"));
        ok(tx.commit());
        for (int i = 0; i < 3; ++i) {
            ok(scene.world.setTransform(scene.panes[i], {{i ? 1000.f : 0.f, 0, -distance}, {}, {1, 1, 1}}));
            scene.world.find<r::MeshInstance>(scene.panes[i])->materials[0] = material;
        }
        scene.options.atmosphere->toneMap = r::ToneMap::None;
        const auto drawn = scene.draw(dev, materials);
        std::array<int, 3> count{};  // Black, white and between, away from the edges of the pane.
        for (std::size_t y = 0; y < size; ++y)
            for (std::size_t x = 0; x < size; ++x) {
                const auto i = y * size + x;
                if (!x || !y || x + 1 == size || y + 1 == size || !drawn.ids[i] || !drawn.ids[i - 1] || !drawn.ids[i + 1] || !drawn.ids[i - size] || !drawn.ids[i + size]) continue;
                const int c = drawn.rgba[i * 4];
                ++count[c < 8 ? 0 : c > 247 ? 1 : 2];
            }
        return count;
    };
    CHECK(seen(r::Filter::Crisp, 1.5f)[2] == 0);   // Close up as sharp as with nearest,
    CHECK(seen(r::Filter::Nearest, 1.5f)[2] == 0);
    const auto far = seen(r::Filter::Crisp, 30);  // and gray far away, where nearest shows black and white grains.
    CHECK(far[2] > 0 && far[0] + far[1] == 0);
    const auto grains = seen(r::Filter::Nearest, 10);
    CHECK(grains[0] + grains[1] > 0 && grains[2] == 0);
}
}  // namespace

int main(int argc, char** argv) {
    return onEveryAdapter("LensLightTests", argc, argv, [](Device& dev, rr::Materials& materials) {
        testProjection(dev, materials);
        testLayers(dev, materials);
        testNatural(dev, materials);
        testCrisp(dev, materials);
    });
}
