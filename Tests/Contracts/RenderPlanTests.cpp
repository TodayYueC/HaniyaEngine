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

}  // namespace

void runRenderPlanTests(Device& device, rr::Materials& materials) {
    testFirstFrameLens(device, materials);
    testPlansKept(device, materials);
}
