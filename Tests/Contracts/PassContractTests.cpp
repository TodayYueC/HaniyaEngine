// What a custom pass may rely on (linked into RenderGraphTests): scene colour is linear, a named
// target starts out empty, and a scene view gets the lighting inputs of the main one.
#include "RendererTestSupport.hpp"

#include <utility>

using namespace renderertest;

namespace {

struct Stage {
    r::World world;
    r::Resources resources;
    r::MeshHandle quad;
    rr::GpuDevice objects;
    r::DeviceCache cache;
    rr::Renderer renderer;
    std::uint64_t number = 0;

    Stage(Device& device, rr::Materials& materials) : objects(device), cache(objects), renderer(device, objects, cache, materials) {
        ok(r::install(world));
        auto tx = resources.begin();
        quad = value(tx.mesh(makeQuad(2, 2), "quad"));
        ok(tx.commit());
    }
    r::MaterialHandle material(const r::MaterialData& data) {
        auto tx = resources.begin();
        auto h = value(tx.material(data, "material " + std::to_string(++materials)));
        ok(tx.commit());
        return h;
    }
    r::EntityHandle place(r::Vec3 at, r::MaterialHandle material, std::uint32_t layers = 1) {
        const auto e = value(world.create());
        ok(world.setTransform(e, {at, {}, {1, 1, 1}}));
        auto instance = makeInst(quad, material);
        instance.layers = layers;
        ok(world.add(e, instance));
        return e;
    }
    void camera(std::uint32_t layers = 1) {
        const auto e = value(world.create());
        ok(world.setTransform(e, {{0, 0, 6}, {}, {1, 1, 1}}));
        ok(world.add(e, lens(layers)));
    }
    static r::Lens lens(std::uint32_t layers = 1) {
        r::Lens l;
        l.orthographic = true;
        l.height = 2;
        l.layers = layers;
        return l;
    }
    std::array<std::uint8_t, 4> centre(Device& device, const rr::Options& options, rr::Stats* stats = nullptr) {
        return pixel(renderImg(device, renderer, cache, world, resources, 16, 16, options, ++number, stats), 16, 8, 8);
    }

private:
    int materials = 0;
};

r::MaterialData flat(r::Color color) {
    r::MaterialData m;
    m.baseColor = color;
    m.unlit = true;
    if (color.a < 1) m.alpha = r::AlphaMode::Blend;
    return m;
}

rr::RenderPassDesc fullscreen(const char* name, const char* shader, rr::PassSlot slot) {
    rr::RenderPassDesc p;
    p.name = name;
    p.shader = shader;
    p.slot = slot;
    return p;
}

void compile(rr::Materials& materials, const char* name, const char* code, std::vector<r::ShaderTexture> textures = {}) {
    rr::ShaderSource s;
    s.name = name;
    s.mode = rr::ShaderMode::Pass;
    s.code = code;
    s.textures = std::move(textures);
    ok(materials.compile(s));
}

// 0.5 written to the scene is linear light in every slot, whether or not another pass samples it.
void linearSceneColour(Device& device, rr::Materials& materials) {
    compile(materials, "pc_half", "float4 effect(float2 uv) { return float4(0.5, 0.5, 0.5, 1); }\n");
    compile(materials, "pc_copy", "float4 effect(float2 uv) { return source(uv); }\n");
    Stage stage(device, materials);
    stage.camera();
    for (const auto slot : {rr::PassSlot::AfterOpaque, rr::PassSlot::BeforePost, rr::PassSlot::AfterPost}) {
        rr::Options options;
        options.pipeline.passes = {fullscreen("half", "pc_half", slot)};
        const auto alone = stage.centre(device, options);
        auto copy = fullscreen("copy", "pc_copy", slot);
        copy.textures["c"] = {"sceneColor", {}, {}, {}};
        options.pipeline.passes.push_back(copy);
        CHECK(near(alone, {186, 186, 186, 255}));
        CHECK(stage.centre(device, options) == alone);
    }
}

// Without HDR the scene is stored with sRGB steps, so dark linear values survive tone mapping.
void ldrKeepsDarks(Device& device, rr::Materials& materials) {
    Stage stage(device, materials);
    stage.camera();
    stage.place({0, 0, 0}, stage.material(flat({.002f, .002f, .002f, 1})));
    rr::Options options;
    options.atmosphere = bareAtm();
    options.atmosphere->toneMap = rr::ToneMap::None;
    const auto hdr = stage.centre(device, options);
    options.atmosphere->hdr = false;
    CHECK(near(stage.centre(device, options), hdr, 2));
}

// The first pass of a named target adds onto black, not onto what the pooled texture held.
void targetsStartEmpty(Device& device, rr::Materials& materials) {
    compile(materials, "pc_quarter", "float4 effect(float2 uv) { return float4(0.25, 0, 0, 1); }\n");
    compile(materials, "pc_show", "float4 effect(float2 uv) { return float4(sample_glow(uv).rgb, 1); }\n", {"glow"});
    Stage stage(device, materials);
    stage.camera();
    rr::Options options;
    options.pipeline.targets = {{"glow", 0, 0, 1, r::PixelFormat::RGBA16F, r::TextureUsage::RenderTarget | r::TextureUsage::Sampled}};
    auto first = fullscreen("first", "pc_quarter", rr::PassSlot::AfterOpaque);
    first.outputTarget = "glow";
    first.blend = r::BlendMode::Additive;
    auto second = first;
    second.name = "second";
    auto show = fullscreen("show", "pc_show", rr::PassSlot::AfterPost);
    show.textures["glow"] = {"glow", {}, {}, {}};
    options.pipeline.passes = {first, second, show};
    for (int i = 0; i < 4; ++i)
        CHECK(near(stage.centre(device, options), {186, 0, 0, 255}));  // twice a quarter
}

// A view of the scene rendered to a texture on the very frame that builds the IBL cubemaps, from a
// layer the main camera does not draw.
void sceneViewLighting(Device& device, rr::Materials& materials) {
    Stage stage(device, materials);
    auto tx = stage.resources.begin();
    r::TextureData blank;
    blank.width = blank.height = 16;
    blank.format = r::PixelFormat::RGBA16F;
    blank.srgb = false;
    blank.usage = r::TextureUsage::RenderTarget | r::TextureUsage::Sampled;
    const auto screen = value(tx.texture(blank, "screen"));
    ok(tx.commit());
    stage.camera(1);
    auto shown = flat({1, 1, 1, 1});
    shown.baseTexture = screen;
    stage.place({0, 0, 0}, stage.material(shown), 1);
    r::MaterialData lit;
    lit.baseColor = {.8f, .8f, .8f, 1};
    stage.place({0, 0, -20}, stage.material(lit), 2);
    // In front of the subject, towards the light but off the camera's axis of view.
    const auto blocker = stage.place({0, 5, -15}, stage.material(lit), 4);
    const auto sun = value(stage.world.create());
    ok(stage.world.setTransform(sun, {{}, haniya::base::axisAngle({1, 0, 0}, -.785398f), {1, 1, 1}}));
    r::Light light;
    light.castShadows = true;
    ok(stage.world.add(sun, light));

    rr::Options options;
    options.atmosphere = bareAtm();
    options.atmosphere->sky.mode = rr::SkyMode::Gradient;
    options.atmosphere->ibl = {};
    options.atmosphere->ibl.envSize = options.atmosphere->ibl.prefilterSize = 16;
    options.atmosphere->ibl.irradianceSize = 8;
    auto view = fullscreen("view", "", rr::PassSlot::Offscreen);
    view.renderScene = true;
    view.outputTexture = screen;
    view.camera = rr::PassCamera{{}, Stage::lens(2)};
    view.camera->world.origin = {0, 0, -14};
    options.pipeline.passes = {view};
    rr::Stats stats;
    const auto early = stage.centre(device, options, &stats);
    CHECK(stats.iblRebuilds == 1 && early[0] > 60);
    CHECK(stage.centre(device, options, &stats) == early && stats.iblRebuilds == 0);
    // Slots after the shadow pass see its cascades.
    options.pipeline.passes[0].slot = rr::PassSlot::BeforeOpaque;
    const auto shadowed = stage.centre(device, options);
    CHECK(shadowed[0] + 20 < early[0]);
    ok(stage.world.destroy(blocker));
    CHECK(near(stage.centre(device, options), early, 1));
}

// Blended panes sort by depth for the camera that draws them, also when it is the pass's own.
void sceneViewBlendOrder(Device& device, rr::Materials& materials) {
    Stage stage(device, materials);
    auto tx = stage.resources.begin();
    r::TextureData blank;
    blank.width = blank.height = 16;
    blank.srgb = false;
    blank.usage = r::TextureUsage::RenderTarget | r::TextureUsage::Sampled;
    const auto screen = value(tx.texture(blank, "mirror"));
    ok(tx.commit());
    stage.camera(1);
    auto shown = flat({1, 1, 1, 1});
    shown.baseTexture = screen;
    stage.place({0, 0, 0}, stage.material(shown), 1);
    auto red = flat({1, 0, 0, .9f}), green = flat({0, 1, 0, .9f});
    red.doubleSided = green.doubleSided = true;
    stage.place({0, 0, -10}, stage.material(red), 2);
    stage.place({0, 0, -12}, stage.material(green), 2);
    rr::Options options;
    auto view = fullscreen("view", "", rr::PassSlot::Offscreen);
    view.renderScene = true;
    view.outputTexture = screen;
    view.clearColor = r::Color{0, 0, 0, 1};
    view.camera = rr::PassCamera{{}, Stage::lens(2)};
    view.camera->world.origin = {0, 0, -5};
    options.pipeline.passes = {view};
    const auto front = stage.centre(device, options);
    CHECK(front[0] > front[1] + 60);
    // From behind, green is nearer.
    options.pipeline.passes[0].camera->world.axis = {r::Vec3{-1, 0, 0}, r::Vec3{0, 1, 0}, r::Vec3{0, 0, -1}};
    options.pipeline.passes[0].camera->world.origin = {0, 0, -17};
    const auto back = stage.centre(device, options);
    CHECK(back[1] > back[0] + 60);
}

// Draws the scene's red pane, then a pass that samples the scene and writes it back.
struct Sampled : Stage {
    Device& device;
    rr::Stats stats;
    Sampled(Device& d, rr::Materials& materials) : Stage(d, materials), device(d) {
        camera();
        place({0, 0, 0}, material(flat({.5f, 0, 0, 1})));
    }
    std::vector<std::uint8_t> draw(rr::RenderPassDesc pass) {
        pass.textures["scene"] = {"sceneColor", {}, {}, {}};
        rr::Options options;
        options.pipeline.passes = {pass};
        return renderImg(device, renderer, cache, world, resources, 16, 16, options, ++number, &stats);
    }
};
constexpr rr::PassSlot sceneSlots[] = {rr::PassSlot::AfterOpaque, rr::PassSlot::BeforePost, rr::PassSlot::AfterPost};

// The scene stays where such a pass does not draw.
void uncoveredSceneIsKept(Device& device, rr::Materials& materials) {
    rr::ShaderSource raw;
    raw.name = "pc_corner";
    raw.mode = rr::ShaderMode::Raw;
    raw.textures = {"scene"};
    raw.code = R"(
struct POut { float4 pos : SV_Position; };
[shader("vertex")]
POut vsMain(uint id : SV_VertexID) {
    float2 corners[3] = {float2(-1.0, -1.0), float2(-0.25, -1.0), float2(-1.0, -0.25)};
    POut o;
    o.pos = float4(corners[id], 0.0, 1.0);
    return o;
}
[shader("fragment")]
float4 fsMain(POut i) : SV_Target {
    bindMaterial(0u);
    return float4(0.0, sample_scene(float2(0.5, 0.5)).r, 0.0, 1.0);
}
)";
    ok(materials.compile(raw));
    Sampled scene(device, materials);
    for (const auto slot : sceneSlots) {
        const auto image = scene.draw(fullscreen("corner", "pc_corner", slot));
        CHECK(near(pixel(image, 16, 8, 8), {186, 0, 0, 255}) && near(pixel(image, 16, 1, 14), {0, 186, 0, 255}));
    }
}

void discardedSceneIsKept(Device& device, rr::Materials& materials) {
    compile(materials, "pc_hole", "float4 effect(float2 uv) { if (uv.x > 0.25) discard; return float4(0, source(uv).r, 0, 1); }\n");
    Sampled scene(device, materials);
    const auto image = scene.draw(fullscreen("hole", "pc_hole", rr::PassSlot::BeforePost));
    CHECK(near(pixel(image, 16, 8, 8), {186, 0, 0, 255}) && near(pixel(image, 16, 1, 8), {0, 186, 0, 255}));
}

// Blending lands on the scene. A pass that replaces every pixel pays for no copy.
void blendedSceneIsKept(Device& device, rr::Materials& materials) {
    compile(materials, "pc_green", "float4 effect(float2 uv) { return float4(0, source(uv).r * 0.5, 0, 1); }\n");
    Sampled scene(device, materials);
    for (const auto slot : sceneSlots) {
        auto pass = fullscreen("green", "pc_green", slot);
        CHECK(near(pixel(scene.draw(pass), 16, 8, 8), {0, 136, 0, 255}));
        const auto draws = scene.stats.drawCalls;
        pass.blend = r::BlendMode::Additive;
        CHECK(near(pixel(scene.draw(pass), 16, 8, 8), {186, 136, 0, 255}));
        CHECK(scene.stats.drawCalls == draws + 1);
    }
}

// A persistent texture written by a compute pass shows this frame's texels on the materials that
// sample it later in the same list.
void computeTextureIsCurrent(Device& device, rr::Materials& materials) {
    rr::ShaderSource fill;
    fill.name = "pc_fill";
    fill.mode = rr::ShaderMode::Compute;
    fill.storageTextures = {"image"};
    fill.uniforms = {{"level", r::UniformType::Float}};
    fill.code = R"(
[shader("compute")]
[numthreads(8, 8, 1)]
void csMain(uint3 id : SV_DispatchThreadID) {
    bindPass();
    storage_image[id.xy] = float4(u.level, 1.0 - u.level, 0.0, 1.0);
}
)";
    ok(materials.compile(fill));
    Stage stage(device, materials);
    auto tx = stage.resources.begin();
    r::TextureData blank;
    blank.width = blank.height = 256;
    blank.srgb = false;
    blank.usage = r::TextureUsage::Storage | r::TextureUsage::Sampled;
    const auto image = value(tx.texture(blank, "computed"));
    ok(tx.commit());
    stage.camera();
    auto shown = flat({1, 1, 1, 1});
    shown.baseTexture = image;
    stage.place({0, 0, 0}, stage.material(shown));
    auto pass = fullscreen("fill", "pc_fill", rr::PassSlot::Offscreen);
    pass.kind = rr::PassKind::Compute;
    pass.dispatch = {32, 32, 1};
    pass.storageTextures["image"] = {"", image, 0, 0, rr::StorageAccess::Write};
    for (int i = 0; i < 8; ++i) {
        pass.uniforms["level"] = r::UniformValue::fromFloat(i % 2 ? 1.0f : 0.0f);
        rr::Options options;
        options.pipeline.passes = {pass};
        const auto expected = i % 2 ? std::array<std::uint8_t, 4>{255, 0, 0, 255} : std::array<std::uint8_t, 4>{0, 255, 0, 255};
        CHECK(near(stage.centre(device, options), expected));
    }
}

}  // namespace

void runPassContractTests(Device& device, rr::Materials& materials) {
    const std::pair<const char*, void (*)(Device&, rr::Materials&)> tests[] = {
        {"linear scene colour", linearSceneColour}, {"LDR keeps darks", ldrKeepsDarks},
        {"targets start empty", targetsStartEmpty}, {"scene view lighting", sceneViewLighting},
        {"scene view blend order", sceneViewBlendOrder}, {"uncovered scene is kept", uncoveredSceneIsKept},
        {"discarded scene is kept", discardedSceneIsKept}, {"blended scene is kept", blendedSceneIsKept},
        {"compute texture is current", computeTextureIsCurrent}};
    std::string failed;
    for (const auto& [name, test] : tests)
        try {
            test(device, materials);
        } catch (const std::exception& e) {
            failed += std::string("\n  ") + name + ": " + e.what();
        }
    if (!failed.empty()) throw std::runtime_error("pass contracts" + failed);
}
