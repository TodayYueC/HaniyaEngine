// What passes draw into the picture before the scene (linked into SceneShaderTests): it lies on the sky and under the objects.
#include "SceneSupport.hpp"

namespace {
using namespace m2btest;
constexpr std::array<int, 3> red{255, 0, 0}, green{0, 255, 0}, blue{0, 0, 255}, black{0, 0, 0};

rr::Atmosphere air(rr::SkyMode mode) {
    rr::Atmosphere a;
    a.toneMap = rr::ToneMap::None;
    a.bloom.enabled = a.ibl.enabled = false;
    a.sky.mode = mode;
    if (mode == rr::SkyMode::Gradient) a.sky.shader = "blueSky";
    return a;
}

// A red object 1 unit wide in the middle; the picture is 2 units high.
void anObject(Scene& s) { s.quad(Scene::plain({1, 0, 0, 1}), 0.5f, 0); }

void compileAll(rr::Materials& materials) {
    rr::ShaderSource sky;
    sky.name = "blueSky";
    sky.code = "float3 sky(float3 dir, EnvContext ctx) { return float3(0, 0, 1); }";
    sky.mode = rr::ShaderMode::Hooks;
    sky.hooks = rr::ShaderHook::Sky;
    ok(materials.compile(sky));
    ok(materials.compile(passShader("back", "float4 effect(float2 uv) { return float4(0, 1, 0, 1); }")));
    ok(materials.compile(passShader("half", "float4 effect(float2 uv) { if (uv.x > 0.5) discard; return float4(0, 1, 0, 1); }")));
    ok(materials.compile(passShader("swap", "float4 effect(float2 uv) { return source(uv).brga; }")));
}

// With every way to smooth and every background, the pass stays behind the object.
void testKept(Device& dev, rr::Materials& materials) {
    for (const auto mode : {std::optional<rr::SkyMode>{}, std::optional(rr::SkyMode::None), std::optional(rr::SkyMode::Gradient)})
        for (const std::uint32_t samples : {1u, 4u})
            for (const bool temporal : {false, true})
                for (const auto slot : {rr::PassSlot::Offscreen, rr::PassSlot::BeforeOpaque}) {
                    Scene s;
                    anObject(s);
                    if (mode) s.options.atmosphere = air(*mode);
                    s.options.antialias.samples = samples;
                    s.options.antialias.temporal = temporal;
                    s.options.pipeline.passes = {pass("back", "back", slot)};
                    s.draw(dev, materials);
                    const auto picture = s.draw(dev, materials);
                    CHECK(is(picture, 2, 2, green) && is(picture, 29, 29, green) && is(picture, 16, 16, red));
                }
}

// What a pass leaves out shows the sky, and source() reads the sky.
void testOnTheSky(Device& dev, rr::Materials& materials) {
    for (const std::uint32_t samples : {1u, 4u}) {
        Scene s;
        anObject(s);
        s.options.atmosphere = air(rr::SkyMode::Gradient);
        s.options.antialias.samples = samples;
        s.options.pipeline.passes = {pass("half", "half", rr::PassSlot::BeforeOpaque)};
        auto picture = s.draw(dev, materials);
        CHECK(is(picture, 2, 2, green) && is(picture, 29, 2, blue) && is(picture, 16, 16, red));
        s.options.pipeline.passes = {pass("swap", "swap", rr::PassSlot::BeforeOpaque)};
        picture = s.draw(dev, materials);
        CHECK(is(picture, 2, 2, red) && is(picture, 16, 16, red));
        s.options.pipeline.passes.push_back(pass("again", "swap", rr::PassSlot::BeforeOpaque));
        picture = s.draw(dev, materials);
        CHECK(is(picture, 2, 2, green) && is(picture, 16, 16, red));
    }
}

// With scene: transparent the opaque part comes from passes, and the picture begun before stays under both.
void testParts(Device& dev, rr::Materials& materials) {
    for (const std::uint32_t samples : {1u, 4u}) {
        Scene s;
        anObject(s);
        auto glass = Scene::plain({0, 0, 1, 0.5f});
        glass.blend = r::BlendMode::AlphaBlend;
        s.quad(glass, 0.25f, 1);
        s.options.atmosphere = air(rr::SkyMode::Gradient);
        s.options.antialias.samples = samples;
        s.options.pipeline.scene = r::SceneQueue::Transparent;
        // The depth of the scene with its colours: the sky stays around them, and the glass is drawn once.
        auto depth = pass("depth", "", rr::PassSlot::BeforeOpaque);
        depth.renderScene = true;
        depth.depthTarget = "sceneDepth";
        s.options.pipeline.passes = {depth};
        auto picture = s.draw(dev, materials);
        CHECK(is(picture, 2, 2, blue) && is(picture, 10, 10, red) && is(picture, 16, 16, {shown(0.5f), 0, shown(0.5f)}));
        s.options.pipeline.scene = r::SceneQueue::None;
        picture = s.draw(dev, materials);
        CHECK(is(picture, 2, 2, blue) && is(picture, 10, 10, red) && is(picture, 16, 16, {shown(0.5f), 0, shown(0.5f)}));
        s.options.pipeline.scene = r::SceneQueue::Opaque;
        s.options.pipeline.passes = {pass("back", "back", rr::PassSlot::BeforeOpaque)};
        picture = s.draw(dev, materials);
        CHECK(is(picture, 2, 2, green) && is(picture, 16, 16, red));
    }
}

// A camera that shows its picture on that of another begins with its own background.
void testInset(Device& dev, rr::Materials& materials) {
    Scene s;
    anObject(s);
    const auto cam = value(s.world.create());
    ok(s.world.setTransform(cam, {{100, 0, 5}, {}, {1, 1, 1}}));
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 2;
    lens.order = 1;
    lens.viewport = {0.25f, 0.25f, 0.5f, 0.5f};
    ok(s.world.add(cam, lens));
    s.options.atmosphere = air(rr::SkyMode::Gradient);
    s.options.pipeline.passes = {pass("back", "back", rr::PassSlot::BeforeOpaque)};
    const auto picture = s.draw(dev, materials);
    CHECK(is(picture, 2, 2, green) && is(picture, 16, 16, blue));
}

// The colour of the scene is light, which is never negative; a target of one's own keeps what the surface hook wrote.
void testNegative(Device& dev, rr::Materials& materials) {
    rr::ShaderSource minus;
    minus.name = "minus";
    minus.code = "void surface(inout Surface s, SurfaceContext ctx) { s.albedo.rgb = float3(0); s.emissive = float3(-0.5, -0.25, 1); }";
    minus.mode = rr::ShaderMode::Hooks;
    minus.hooks = rr::ShaderHook::Surface;
    ok(materials.compile(minus));
    rr::ShaderSource keep;
    keep.name = "keepMarks";
    keep.code = "float4 output(Surface s, SurfaceContext ctx) { return float4(s.emissive, 1); }";
    keep.mode = rr::ShaderMode::Hooks;
    keep.hooks = rr::ShaderHook::Output;
    ok(materials.compile(keep));
    ok(materials.compile(passShader("below", "float4 effect(float2 uv) { return float4(-source(uv).rg, source(uv).b, 1); }")));
    ok(materials.compile(passShader("marks", "float4 effect(float2 uv) { return float4(-load_marks(int2(uv * 32)).rg, load_marks(int2(uv * 32)).b, 1); }", {}, {{"marks"}})));
    Scene s;
    auto m = Scene::plain({1, 1, 1, 1});
    m.shader = "minus";
    s.quad(m, 0.5f, 0);
    s.options.pipeline.passes = {pass("below", "below")};
    CHECK(is(s.draw(dev, materials), 16, 16, blue));
    auto store = pass("store", "keepMarks", rr::PassSlot::BeforeOpaque);
    store.renderScene = true;
    store.outputTarget = "marks";
    auto show = pass("show", "marks");
    show.textures["marks"].target = "marks";
    s.options.pipeline.targets = {target("marks", r::PixelFormat::RGBA16F)};
    s.options.pipeline.passes = {store, show};
    CHECK(is(s.draw(dev, materials), 16, 16, {shown(0.5f), shown(0.25f), 255}));
}

// Without such a pass nothing is drawn in another order.
void testUntouched(Device& dev, rr::Materials& materials) {
    Scene s;
    anObject(s);
    s.options.pipeline.targets = {target("own", r::PixelFormat::RGBA16F)};
    auto own = pass("own", "back", rr::PassSlot::BeforeOpaque);
    own.outputTarget = "own";
    s.options.pipeline.passes = {own};
    const auto picture = s.draw(dev, materials);
    CHECK(is(picture, 2, 2, black) && is(picture, 16, 16, red));
}
}  // namespace

void runBeforeSceneTests(Device& dev, rr::Materials& materials) {
    compileAll(materials);
    testKept(dev, materials);
    testOnTheSky(dev, materials);
    testParts(dev, materials);
    testInset(dev, materials);
    testNegative(dev, materials);
    testUntouched(dev, materials);
}
