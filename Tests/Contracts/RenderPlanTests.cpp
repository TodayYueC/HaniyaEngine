// Draw plans kept between frames (linked into RenderGraphTests).
#include "RendererTestSupport.hpp"

#include <cstring>
#include <memory>

using namespace renderertest;

namespace {

// A pane in front of an orthographic camera (near 1, far 11), lit by a light that casts shadows.
struct PlanScene {
    r::World world;
    r::Resources resources;
    r::EntityHandle pane;

    PlanScene() {
        ok(r::install(world));
        auto tx = resources.begin();
        const auto mesh = value(tx.mesh(makeQuad(2, 2), "pane"));
        const auto material = value(tx.material(r::MaterialData{}, "pane"));
        ok(tx.commit());
        pane = value(world.create());
        ok(world.add(pane, makeInst(mesh, material)));
        const auto sun = value(world.create());
        r::Light light;
        light.castShadows = true;
        ok(world.add(sun, light));
        const auto label = value(world.create());  // a canvas view next to the 3D one
        ok(world.setTransform(label, {{.9f, .9f, 0}, {}, {.01f, .01f, .01f}}));
        ok(world.add(label, makeInst(mesh, material)));
        ok(world.add(label, r::Canvas{0, 0}));
        const auto camera = value(world.create());
        ok(world.setTransform(camera, {{0, 0, 6}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.orthographic = true;
        lens.height = 2;
        lens.nearPlane = 1;
        lens.farPlane = 11;
        ok(world.add(camera, lens));
    }
    void addLamp() {
        const auto lamp = value(world.create());
        r::Light light;
        light.kind = r::LightKind::Point;
        ok(world.add(lamp, light));
    }
};

// Planning the shadow cascades appends views after the main one. A renderer's first frame must
// still take the lens from the main view, so linearizeDepth() is right from the start. The light
// count varies the size of the frame's own allocations, which used to land on the freed view.
void testFirstFrameLens(Device& dev, rr::Materials& materials) {
    rr::ShaderSource depth;
    depth.name = "plan_depth";
    depth.mode = rr::ShaderMode::Pass;
    depth.code = "float4 effect(float2 uv) { return float4(linearizeDepth(sceneDepth(uv)) / 12.0, 0, 0, 1); }\n";
    ok(materials.compile(depth));
    rr::Options options;
    rr::RenderPassDesc pass;
    pass.name = "depth";
    pass.slot = rr::PassSlot::AfterPost;
    pass.shader = depth.name;
    pass.textures["d"] = {"sceneDepth", {}, {}, {}};
    options.pipeline.passes = {pass};
    options.shadowSize = 64;
    PlanScene scene;
    for (int lamps = 0; lamps < 12; ++lamps) {
        rr::GpuDevice objects(dev);
        r::DeviceCache cache(objects);
        rr::Renderer renderer(dev, objects, cache, materials);
        const auto image = renderImg(dev, renderer, cache, scene.world, scene.resources, 16, 16, options, 1, nullptr, Format::RGBA8Srgb);
        const auto again = renderImg(dev, renderer, cache, scene.world, scene.resources, 16, 16, options, 2, nullptr, Format::RGBA8Srgb);
        CHECK(near(pixel(image, 16, 8, 8), {188, 0, 0, 255}));  // 6 / 12 in linear light
        CHECK(image == again);
        scene.addLamp();
    }
}

// Views, cascades and scene passes keep their batches while order, bindings and shaders stand,
// with an atmosphere and custom shaders too. Moving things only moves their pixels.
void testPlansKept(Device& dev, rr::Materials& materials) {
    rr::ShaderSource tint;
    tint.name = "plan_tint";
    tint.mode = rr::ShaderMode::Hooks;
    tint.hooks = rr::ShaderHook::Surface;
    tint.code = "void surface(inout Surface s, SurfaceContext ctx) { s.albedo.rgb = float3(1, 0, 0); }\n";
    ok(materials.compile(tint));
    PlanScene scene;
    r::MaterialData custom;
    custom.shader = tint.name;
    r::TextureData blank;
    blank.width = blank.height = 16;
    blank.usage = r::TextureUsage::RenderTarget | r::TextureUsage::Sampled;
    blank.srgb = false;
    auto tx = scene.resources.begin();
    const auto material = value(tx.material(custom, "custom"));
    const auto monitor = value(tx.texture(blank, "monitor"));
    ok(tx.commit());
    scene.world.find<r::MeshInstance>(scene.pane)->materials[0] = material;

    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);
    r::FrameExtractor extractor;
    rr::Options options;
    options.resources = &scene.resources;
    options.atmosphere = bareAtm();
    rr::RenderPassDesc view;
    view.name = "view";
    view.slot = rr::PassSlot::Offscreen;
    view.renderScene = true;
    view.outputTexture = monitor;
    view.camera = rr::PassCamera{{}, {}};
    view.camera->world.origin = {0, 0, 4};
    options.pipeline.passes = {view};
    const auto target = value(dev.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget | CopySource, "plan target"}));
    std::uint64_t number = 0;
    auto draw = [&](std::size_t& rebuilt) {
        const auto frame = value(extractor.extract(scene.world, scene.resources, ++number));
        ok(cache.prepare(*frame));
        auto list = dev.commands();
        rebuilt = value(renderer.draw(*frame, list, target, options)).rebuiltPlans;
        ok(dev.submit(std::move(list)));
        ok(dev.waitIdle());
        cache.complete(number, scene.resources);
        return value(dev.read(target));
    };
    std::size_t rebuilt = 0;
    const auto first = draw(rebuilt);
    CHECK(rebuilt == 6);  // main view, scene pass, canvas and three cascades
    CHECK(draw(rebuilt) == first && rebuilt == 0);
    options.atmosphere->fog.enabled = true;  // changes pixels, not batches
    draw(rebuilt);
    CHECK(rebuilt == 0);
    options.atmosphere->fog.enabled = false;
    ok(scene.world.setTransform(scene.pane, {{3, 0, 0}, {}, {1, 1, 1}}));
    const auto moved = draw(rebuilt);
    CHECK(rebuilt == 0 && pixel(moved, 16, 4, 8) != pixel(first, 16, 4, 8));
    // A new vertex hook takes the pane out of the standard shadow batches.
    tint.hooks = rr::ShaderHook::Vertex | rr::ShaderHook::Surface;
    tint.code += "void vertex(inout VertexInput v, DrawContext ctx) { v.position.x -= 3; }\n";
    ok(materials.compile(tint));
    const auto hooked = draw(rebuilt);
    CHECK(rebuilt == 6 && pixel(hooked, 16, 4, 8) == pixel(first, 16, 4, 8));
    ok(dev.destroy(target));
}

// Two blended panes seen from the front (view 0) and from behind.
struct TwoSides {
    r::World world;
    r::Resources resources;
    r::TextureHandle screen;
    rr::PassCamera behind;

    explicit TwoSides(int cameras) {
        ok(r::install(world));
        auto tx = resources.begin();
        const auto mesh = value(tx.mesh(makeQuad(2, 2), "pane"));
        r::TextureData blank;
        blank.width = blank.height = 16;
        blank.usage = r::TextureUsage::RenderTarget | r::TextureUsage::Sampled;
        blank.srgb = false;
        screen = value(tx.texture(blank, "screen"));
        for (int i = 0; i < 2; ++i) {
            r::MaterialData m;
            m.baseColor = i ? r::Color{0, 1, 0, .8f} : r::Color{1, 0, 0, .8f};
            m.unlit = m.doubleSided = true;
            m.alpha = r::AlphaMode::Blend;
            const auto pane = value(world.create());
            ok(world.setTransform(pane, {{0, 0, i ? -1.0f : 1.0f}, {}, {1, 1, 1}}));
            ok(world.add(pane, makeInst(mesh, value(tx.material(m, i ? "green" : "red")))));
        }
        ok(tx.commit());
        behind.world.axis = {r::Vec3{-1, 0, 0}, r::Vec3{0, 1, 0}, r::Vec3{0, 0, -1}};
        behind.world.origin = {0, 0, -5};
        behind.lens.orthographic = true;
        behind.lens.height = 2;
        const haniya::base::Quat turned = haniya::base::axisAngle({0, 1, 0}, 3.14159265f);
        for (int i = 0; i < cameras; ++i) {
            const auto camera = value(world.create());
            ok(world.setTransform(camera, {{0, 0, i ? -5.0f : 5.0f}, i ? turned : haniya::base::Quat{}, {1, 1, 1}}));
            auto lens = behind.lens;
            lens.order = i;
            ok(world.add(camera, lens));
        }
    }
};

// A plan sorted for one camera must not serve the next one that lands in its place. Frames come
// from one extractor, as in the player; r::extract() would start every plan over.
void testCameraSwitch(Device& dev, rr::Materials& materials, int cameras, const rr::RenderPassDesc& before,
                      const rr::RenderPassDesc& after, TwoSides& scene) {
    rr::GpuDevice objects(dev);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(dev, objects, cache, materials);
    r::FrameExtractor extractor;
    rr::Options options;
    options.resources = &scene.resources;
    const auto target = value(dev.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget | CopySource, "switch target"}));
    for (std::uint64_t number = 1; number <= 6; ++number) {
        options.pipeline.passes = {number <= 3 ? before : after};
        const auto frame = value(extractor.extract(scene.world, scene.resources, number));
        CHECK(frame->views.size() == static_cast<std::size_t>(cameras));
        ok(cache.prepare(*frame));
        auto list = dev.commands();
        value(renderer.draw(*frame, list, target, options));
        ok(dev.submit(std::move(list)));
        ok(dev.waitIdle());
        cache.complete(number, scene.resources);
        const auto image = value(dev.read(target));

        rr::GpuDevice freshObjects(dev);
        r::DeviceCache freshCache(freshObjects);
        rr::Renderer fresh(dev, freshObjects, freshCache, materials);
        CHECK(image == renderImg(dev, fresh, freshCache, scene.world, scene.resources, 16, 16, options, number));
        const auto centre = pixel(image, 16, 8, 8);
        const int near = number <= 3 ? 1 : 0;  // green from behind, red from the front
        CHECK(centre[near] > centre[1 - near] + 60);
    }
    ok(dev.destroy(target));
}

void testViewIndexSwitch(Device& dev, rr::Materials& materials) {
    TwoSides scene(2);
    rr::RenderPassDesc view;
    view.name = "view";
    view.slot = rr::PassSlot::Offscreen;
    view.renderScene = true;
    view.outputTexture = scene.screen;
    view.viewIndex = 0;  // leaves the view from behind on screen
    auto other = view;
    other.viewIndex = 1;
    testCameraSwitch(dev, materials, 2, view, other, scene);
}

void testPassCameraSwitch(Device& dev, rr::Materials& materials) {
    TwoSides scene(1);
    rr::RenderPassDesc view;
    view.name = "view";
    view.slot = rr::PassSlot::BeforePost;
    view.renderScene = true;
    view.clearColor = r::Color{0, 0, 0, 1};
    view.camera = scene.behind;
    auto other = view;
    other.camera.reset();  // falls back to view 0
    testCameraSwitch(dev, materials, 1, view, other, scene);
}

}  // namespace

void runRenderPlanTests(Device& device, rr::Materials& materials) {
    std::string failed;
    for (auto test : {testFirstFrameLens, testPlansKept, testViewIndexSwitch, testPassCameraSwitch})
        try {
            test(device, materials);
        } catch (const std::exception& e) {
            failed += std::string("\n  ") + e.what();
        }
    if (!failed.empty()) throw std::runtime_error("render plans" + failed);
}
