// M3-H: shaders of the whole scene with inputs of their own: fog, sky, and the output hook of passes that draw the scene.
#include "SceneSupport.hpp"

namespace {
using namespace m2btest;
using r::PixelFormat;
using U = r::UniformType;

rr::ShaderSource hook(std::string name, rr::ShaderHook hooks, std::string code) {
    rr::ShaderSource s;
    s.name = std::move(name);
    s.code = std::move(code);
    s.mode = rr::ShaderMode::Hooks;
    s.hooks = hooks;
    return s;
}

// The material and the fog use the same names for their inputs and helpers, and each gets its own.
void testFog(Device& dev, rr::Materials& materials) {
    auto material = hook("tinted", rr::ShaderHook::Surface, "float3 helper() { return u.tint; }\nvoid surface(inout Surface s, SurfaceContext ctx) { s.albedo.rgb = helper() * sample_map(float2(0.5, 0.5)).rgb; }");
    material.uniforms = {{"tint", U::Vec3}};
    material.textures = {{"map"}};
    ok(materials.compile(material));
    auto fog = hook("haze", rr::ShaderHook::Fog, R"(float3 helper() { return u.tint; }
        float3 fog(float3 rgb, float distance, float3 world, EnvContext ctx) {
            return rgb + helper() + sample_map(float2(0.5, 0.5)).rgb * float3(0, 0, 1) + load_drawn(int2(3, 3)).rgb;
        })");
    fog.uniforms = {{"tint", U::Vec3}};
    fog.textures = {{"map"}, {"drawn"}};
    ok(materials.compile(fog));
    ok(materials.compile(passShader("fill", "float4 effect(float2 uv) { return float4(0, 0.5, 0, 1); }")));
    Scene scene;
    const auto white = value(scene.tx.texture(makeSolidTex(255, 255, 255, 255), "white"));
    r::MaterialData m = Scene::plain({1, 1, 1, 1});
    m.shader = "tinted";
    m.uniforms["tint"] = r::UniformValue::fromVec3(0.25f, 0, 0);
    m.textures["map"] = {white, {}, {}, {}};
    scene.quad(m, 0.5f, 0);
    scene.quad(Scene::plain({0, 0, 0, 1}), 1, -1);
    rr::Atmosphere air;
    air.hdr = true;
    air.toneMap = rr::ToneMap::None;
    air.bloom.enabled = air.ibl.enabled = false;
    air.sky.mode = rr::SkyMode::None;
    air.fog.shader = "haze";
    air.fog.inputs.uniforms["tint"] = r::UniformValue::fromVec3(0.5f, 0, 0);
    air.fog.inputs.textures["map"].texture = white;
    air.fog.inputs.textures["drawn"].target = "drawn";
    scene.options.atmosphere = air;
    scene.options.pipeline.targets = {target("drawn", PixelFormat::RGBA16F)};
    auto fill = pass("fill", "fill", rr::PassSlot::BeforeOpaque);
    fill.outputTarget = "drawn";
    scene.options.pipeline.passes = {fill};
    for (const std::uint32_t samples : {1u, 4u}) {
        scene.options.antialias.samples = samples;
        const auto picture = scene.draw(dev, materials);
        CHECK(is(picture, 16, 16, {shown(0.75f), shown(0.5f), 255}));
        CHECK(is(picture, 2, 2, {shown(0.5f), shown(0.5f), 255}));
    }
    auto& inputs = scene.options.atmosphere->fog.inputs;
    inputs.uniforms.clear();
    CHECK(scene.refusal(dev, materials).find("atmosphere.fog.uniforms.tint") != std::string::npos);
    inputs.uniforms["tint"] = r::UniformValue::fromVec3(0.5f, 0, 0);
    inputs.textures["drawn"].target = "sceneColor";
    CHECK(scene.refusal(dev, materials).find("still being drawn") != std::string::npos);
}

// The sky's inputs change what it shows and what it lights; the light is only made again when they do.
void testSky(Device& dev, rr::Materials& materials) {
    auto sky = hook("painted", rr::ShaderHook::Sky, "float3 sky(float3 dir, EnvContext ctx) { return u.tint * sample_map(float2(0.5, 0.5)).rgb; }");
    sky.uniforms = {{"tint", U::Vec3}};
    sky.textures = {{"map"}};
    ok(materials.compile(sky));
    Scene scene;
    const auto map = value(scene.tx.texture(makeSolidTex(255, 255, 0, 255), "map"));
    r::MaterialData m;
    m.baseColor = {1, 1, 1, 1};
    m.roughness = 1;
    scene.quad(m, 0.5f, 0);
    ok(scene.tx.commit());
    rr::Atmosphere air;
    air.toneMap = rr::ToneMap::None;
    air.bloom.enabled = air.fog.enabled = false;
    air.ibl.envSize = air.ibl.prefilterSize = 16;
    air.ibl.irradianceSize = 8;
    air.sky.shader = "painted";
    air.sky.inputs.uniforms["tint"] = r::UniformValue::fromVec3(0.5f, 0, 0.5f);
    air.sky.inputs.textures["map"].texture = map;
    scene.options.atmosphere = air;
    rr::GpuDevice gdev(dev);
    r::DeviceCache cache(gdev);
    rr::Renderer renderer(dev, gdev, cache, materials);
    r::FrameExtractor ex;
    const auto draw = [&] {
        const auto n = ++scene.frames;
        auto frame = value(ex.extract(scene.world, scene.resources, n, nullptr, n));
        ok(cache.prepare(*frame));
        auto color = value(dev.createTexture({32, 32, Format::RGBA8Unorm, RenderTarget | CopySource, "sky"}));
        auto list = dev.commands();
        auto stats = value(renderer.draw(*frame, list, color, scene.options));
        ok(dev.wait(value(dev.submit(std::move(list)))));
        cache.complete(frame->key.frame, scene.resources);
        auto picture = value(dev.read(color));
        dev.destroy(color);
        return std::pair{std::move(picture), stats.iblRebuilds};
    };
    auto [first, built] = draw();
    CHECK(built == 1 && is(first, 2, 2, {shown(0.5f), 0, 0}));
    const auto lit = pxAt(first, 32, 16, 16);
    CHECK(lit[0] > 100 && lit[1] == 0 && lit[2] == 0);
    CHECK(draw().second == 0);
    scene.options.atmosphere->sky.inputs.uniforms["tint"] = r::UniformValue::fromVec3(0, 0.5f, 0);
    auto [second, again] = draw();
    const auto green = pxAt(second, 32, 16, 16);
    CHECK(again == 1 && is(second, 2, 2, {0, shown(0.5f), 0}) && green[0] == 0 && green[1] > 100);
    // The same slot may hold another version of the texture.
    auto tx = scene.resources.begin();
    ok(tx.replace(map, makeSolidTex(0, 0, 0, 255)));
    ok(tx.commit());
    CHECK(draw().second == 1);
    scene.options.atmosphere->sky.inputs.textures["map"] = {"somewhere", {}, {}, {}, {}};
    CHECK(refused([&] { draw(); }).find("textures, not targets") != std::string::npos);
    CHECK(dev.waitIdle() == std::nullopt);
}

rr::ShaderSource surfaces() {
    auto s = hook("surfaces", rr::ShaderHook::Output, R"(Outputs output(Surface s, SurfaceContext ctx) {
        Outputs o;
        o.color = float4(s.albedo.rgb * u.scale, 1);
        o.normal = s.normal;
        o.id = ctx.material + 1u;
        o.lit = float4(shadedColor(s), s.albedo.a);
        return o;
    })");
    s.uniforms = {{"scale", U::Float}};
    s.outputs = {{"color", U::Vec4}, {"normal", U::Vec3}, {"id", U::Uint}, {"lit", U::Vec4}};
    return s;
}

// Every kind of material goes through the same output hook, and the game puts the picture together itself.
void testOutput(Device& dev, rr::Materials& materials) {
    ok(materials.compile(surfaces()));
    ok(materials.compile(hook("green", rr::ShaderHook::Surface, "void surface(inout Surface s, SurfaceContext ctx) { s.albedo.rgb = float3(0, 1, 0); }")));
    ok(materials.compile(hook("moved", rr::ShaderHook::Vertex | rr::ShaderHook::Light, "void vertex(inout VertexInput v, DrawContext ctx) { v.position.x += 1.0; }\nfloat3 light(Surface s, LightSample l, LightContext ctx) { return float3(0, 0, 0.5); }")));
    ok(materials.compile(passShader("compose", R"(float4 effect(float2 uv) {
        int2 at = int2(uv * 32);
        if (load_id(at).r == 0u) discard;
        if (any(load_normal(at) != float4(0, 0, 1, 1))) return float4(1, 1, 1, 1);
        return at.y < 16 ? load_lit(at) : load_color(at);
    })", {}, {{"color"}, {"normal"}, {"id", r::TextureKind::UintFlat}, {"lit"}})));
    Scene scene;
    const auto named = [](std::string shader) {
        r::MaterialData m = Scene::plain({1, 1, 1, 1});
        m.unlit = false;
        m.shader = std::move(shader);
        return m;
    };
    scene.quad(Scene::plain({1, 0, 0, 1}), 0.25f, 0, -0.75f);
    scene.quad(named("green"), 0.25f, 0, 0);
    scene.quad(named("moved"), 0.25f, 0, -0.25f);
    auto glass = Scene::plain({1, 1, 1, 0.5f});
    glass.blend = r::BlendMode::AlphaBlend;
    scene.quad(glass, 0.25f, 1, -0.75f);
    scene.quad(glass, 0.25f, -1, 0);  // behind, so the depth of the pass must hide it
    const auto lamp = value(scene.world.create());
    r::Light sun;
    sun.castShadows = false;
    ok(scene.world.add(lamp, sun));
    scene.options.ambient = {};
    // A pass that reads the picture makes the engine blend in linear colour, as it does below.
    ok(materials.compile(passShader("same", "float4 effect(float2 uv) { return source(uv); }")));
    scene.options.pipeline.passes = {pass("same", "same")};
    const auto usual = scene.draw(dev, materials);

    auto& p = scene.options.pipeline;
    p.targets = {target("color", PixelFormat::RGBA8), target("normal", PixelFormat::RGBA16F), target("id", PixelFormat::R32UI), target("lit", PixelFormat::RGBA16F)};
    auto draw = pass("surfaces", "surfaces", rr::PassSlot::BeforeOpaque);
    draw.renderScene = true;
    draw.depthTarget = "sceneDepth";
    draw.uniforms["scale"] = r::UniformValue::fromFloat(1);
    for (const auto& name : {"color", "normal", "id", "lit"}) draw.outputs[name].target = name;
    auto compose = pass("compose", "compose", rr::PassSlot::AfterOpaque);
    for (const auto& name : {"color", "normal", "id", "lit"}) compose.textures[name].target = name;
    p.passes = {draw, compose};
    p.scene = r::SceneQueue::Transparent;
    for (const std::uint32_t samples : {1u, 4u}) {
        scene.options.antialias.samples = samples;
        const auto own = scene.draw(dev, materials);
        for (std::uint32_t y : {13u, 14u})  // The half that shows shadedColor().
            for (std::uint32_t x : {4u, 16u, 28u, 10u}) {
                const auto want = pxAt(usual, 32, x, y);
                CHECK(is(own, x, y, {want[0], want[1], want[2]}));
            }
        CHECK(is(own, 16, 18, {0, 255, 0}) && is(own, 28, 18, {255, 255, 255}) && is(own, 4, 18, {255, shown(0.5f), shown(0.5f)}));
    }
    scene.options.antialias.samples = 1;
    p.passes[0].uniforms["scale"] = r::UniformValue::fromFloat(0.25f);
    CHECK(is(scene.draw(dev, materials), 16, 18, {0, shown(0.25f), 0}, 3));
    p.scene = r::SceneQueue::None;
    CHECK(is(scene.draw(dev, materials), 4, 18, {shown(0.25f), 0, 0}, 3));
}

// Values may be blended while the scene is drawn: here the number of see-through layers.
void testQueue(Device& dev, rr::Materials& materials) {
    ok(materials.compile(hook("one", rr::ShaderHook::Output, "float4 output(Surface s, SurfaceContext ctx) { return float4(0.25, 0, 0, 1); }")));
    ok(materials.compile(passShader("see", "float4 effect(float2 uv) { return float4(load_layers(int2(uv * 32)).r, 0, 0, 1); }", {}, {{"layers"}})));
    Scene scene;
    auto glass = Scene::plain({0, 1, 0, 0.5f});
    glass.blend = r::BlendMode::AlphaBlend;
    for (int i = 0; i < 3; ++i) scene.quad(glass, 0.25f + 0.25f * float(i), float(i));
    scene.quad(Scene::plain({1, 1, 1, 1}), 1, -1);
    auto& p = scene.options.pipeline;
    p.targets = {target("layers", PixelFormat::RGBA16F)};
    auto count = pass("count", "one", rr::PassSlot::BeforeOpaque);
    count.renderScene = true;
    count.outputTarget = "layers";
    count.queue = r::SceneQueue::Transparent;
    count.blend = r::BlendMode::Additive;
    auto see = pass("see", "see");
    see.textures["layers"].target = "layers";
    p.passes = {count, see};
    const auto picture = scene.draw(dev, materials);
    CHECK(is(picture, 16, 16, {shown(0.75f), 0, 0}) && is(picture, 10, 16, {shown(0.5f), 0, 0}) && is(picture, 5, 16, {shown(0.25f), 0, 0}) && is(picture, 1, 1, {0, 0, 0}));
}

// A pass that lights what an earlier one kept shows the same picture as the engine: sun, shadow, clusters, IBL and fog.
void testDeferred(Device& dev, rr::Materials& materials) {
    auto keep = hook("keep", rr::ShaderHook::Output, "Outputs output(Surface s, SurfaceContext ctx) { Outputs o; o.color = float4(s.albedo.rgb, s.metallic); o.normal = float4(s.normal, s.roughness); return o; }");
    keep.outputs = {{"color", U::Vec4}, {"normal", U::Vec4}};
    ok(materials.compile(keep));
    const std::string shared = R"(
        float3 lit(float2 uv, float4 color, float4 normal) {
            float3 at = worldPosition(uv, sceneDepth(uv));
            Surface s = surfaceAt(at, normal.xyz, color.rgb, color.a, normal.a);
            float3 back = screenPosition(at);
            if (any(abs(back - float3(uv, sceneDepth(uv))) > 0.0001)) return float3(1, 0, 1);
            float3 sum = standardAmbient(s);
            for (uint i = 0; i < lightCount(s); ++i) sum += standardLight(s, lightAt(s, i));
            return applyFog(uv.x < 0.5 ? sum : standardLighting(s), at);
        })";
    ok(materials.compile(passShader("light", "#include \"haniya/scene.slang\"\n" + shared + "\nfloat4 effect(float2 uv) { int2 at = int2(uv * passSize()); if (sceneDepth(uv) == 1.0) discard; return float4(lit(uv, load_color(at), load_normal(at)), 1); }", {}, {{"color"}, {"normal"}})));
    rr::ShaderSource compute = passShader("lightCompute", "#include \"haniya/scene.slang\"\n" + shared + R"(
        [shader("compute")] [numthreads(8, 8, 1)] void csMain(uint3 id : SV_DispatchThreadID) {
            bindPass();
            if (any(id.xy >= uint2(pc.width, pc.height))) return;
            float2 uv = (float2(id.xy) + 0.5) * texel();
            storage_to[id.xy] = sceneDepth(uv) == 1.0 ? float4(0, 0, 0, 0) : float4(lit(uv, load_color(int2(id.xy)), load_normal(int2(id.xy))), 1);
        })", {}, {{"color"}, {"normal"}});
    compute.mode = rr::ShaderMode::Compute;
    compute.storageTextures = {{"to"}};
    ok(materials.compile(compute));
    ok(materials.compile(passShader("show", "float4 effect(float2 uv) { float4 c = load_from(int2(uv * passSize())); if (c.a == 0) discard; return c; }", {}, {{"from"}})));

    r::World world;
    r::Resources resources;
    ok(r::install(world));
    auto tx = resources.begin();
    const auto add = [&](haniya::world::Transform at) {
        const auto e = value(world.create());
        ok(world.setTransform(e, at));
        return e;
    };
    ok(world.add(add({{0, 3, 7}, {-0.19996001f, 0, 0, 0.97980406f}, {1, 1, 1}}), r::Lens{}));
    const auto mesh = value(tx.mesh(makeQuad(1), "wall"));
    const auto wall = [&](haniya::world::Transform at, r::Color color, float metallic, float roughness) {
        r::MaterialData m;
        m.baseColor = color;
        m.metallic = metallic;
        m.roughness = roughness;
        m.doubleSided = true;
        ok(world.add(add(at), makeInst(mesh, value(tx.material(m, "m" + std::to_string(color.r))))));
    };
    wall({{0, 0, 0}, {-0.70710678f, 0, 0, 0.70710678f}, {5, 5, 5}}, {0.8f, 0.7f, 0.6f, 1}, 0, 0.6f);
    wall({{0, 1, 0}, {0, 0.38176015f, 0, 0.92426143f}, {1, 1, 1}}, {0.9f, 0.3f, 0.2f, 1}, 1, 0.3f);
    ok(tx.commit());
    r::Light sun;
    ok(world.add(add({{0, 0, 0}, {-0.40000880f, 0.30000660f, 0, 0.86601905f}, {1, 1, 1}}), sun));
    r::Light lamp;
    lamp.kind = r::LightKind::Point;
    lamp.color = {0.2f, 0.5f, 1};
    lamp.intensity = 3;
    lamp.range = 6;
    ok(world.add(add({{2, 1, 2}, {}, {1, 1, 1}}), lamp));

    rr::Options options;
    options.resources = &resources;
    options.atmosphere = rr::Atmosphere{};
    options.atmosphere->bloom.enabled = false;
    options.atmosphere->fog.start = 2;
    options.atmosphere->fog.density = 0.05f;
    ok(materials.compile(passShader("same", "float4 effect(float2 uv) { return source(uv); }")));
    options.pipeline.passes = {pass("same", "same")};
    const auto usual = renderFrame(dev, materials, world, resources, 64, 64, options).rgba;
    auto& p = options.pipeline;
    p.scene = r::SceneQueue::Transparent;
    p.targets = {target("color", PixelFormat::RGBA32F, 64), target("normal", PixelFormat::RGBA32F, 64), target("lit", PixelFormat::RGBA16F, 64)};
    p.targets[2].usage = r::TextureUsage::Sampled | r::TextureUsage::Storage;
    auto draw = pass("keep", "keep", rr::PassSlot::BeforeOpaque);
    draw.renderScene = true;
    draw.depthTarget = "sceneDepth";
    auto light = pass("light", "light", rr::PassSlot::AfterOpaque);
    for (const auto& name : {"color", "normal"}) draw.outputs[name].target = name, light.textures[name].target = name;
    p.passes = {draw, light};
    const auto same = [&](const std::vector<std::uint8_t>& own) {
        int most = 0;
        for (std::size_t i = 0; i < own.size(); ++i) most = std::max(most, std::abs(int(own[i]) - int(usual[i])));
        if (most > 1) std::cerr << "  differs by " << most << '\n';
        return most <= 1;
    };
    CHECK(same(renderFrame(dev, materials, world, resources, 64, 64, options, 2).rgba));
    light.kind = rr::PassKind::Compute;
    light.shader = "lightCompute";
    light.dispatch = {8, 8, 1};
    light.storageTextures["to"].target = "lit";
    auto show = pass("show", "show", rr::PassSlot::AfterOpaque);
    show.textures["from"].target = "lit";
    p.passes = {draw, light, show};
    CHECK(same(renderFrame(dev, materials, world, resources, 64, 64, options, 3).rgba));
}

void testRefusals(Device& dev, rr::Materials& materials) {
    const auto compile = [&](const rr::ShaderSource& s) {
        const auto e = materials.compile(s);
        return e ? describe(*e) : std::string();
    };
    CHECK(compile(passShader("far", "float4 effect(float2 uv) { return float4(worldPosition(uv, 1), 1); }")).find("add #include \"haniya/scene.slang\"") != std::string::npos);
    // A shader of one's own may use the same names while it does not ask for the library.
    CHECK(compile(passShader("own", "static const float PI = 3.0;\nstruct Surface { float d; };\nfloat4 effect(float2 uv) { Surface s; s.d = PI; return float4(s.d, 0, 0, 1); }")).empty());
    auto both = hook("both", rr::ShaderHook::Output | rr::ShaderHook::Surface, "");
    CHECK(compile(both).find("stands alone") != std::string::npos);
    CHECK(compile(hook("broken", rr::ShaderHook::Output, "\nfloat4 output(Surface s, SurfaceContext ctx) {\n  return s.nothing;\n}")).find("line 3") != std::string::npos);
    CHECK(compile(hook("broken", rr::ShaderHook::Sky, "\nfloat3 sky(float3 dir, EnvContext ctx) {\n  return u.nothing;\n}")).find("shader.broken: line 3") != std::string::npos);
    ok(materials.compile(surfaces()));
    ok(materials.compile(passShader("plain", "float4 effect(float2 uv) { return float4(1, 1, 1, 1); }")));
    Scene scene;
    scene.quad(Scene::plain({1, 1, 1, 1}), 1, 0);
    auto wrong = pass("wrong", "plain");
    wrong.renderScene = true;
    scene.options.pipeline.passes = {wrong};
    CHECK(scene.refusal(dev, materials).find("no output hook") != std::string::npos);
    scene.options.pipeline.passes[0].shader = "surfaces";
    CHECK(scene.refusal(dev, materials).find("say where this output goes") != std::string::npos);
}
}  // namespace

void runBeforeSceneTests(Device& dev, rr::Materials& materials);

int main(int argc, char** argv) {
    return onEveryAdapter("SceneShaderTests", argc, argv, [](Device& dev, rr::Materials& materials) {
        testFog(dev, materials);
        testSky(dev, materials);
        testOutput(dev, materials);
        testQueue(dev, materials);
        testDeferred(dev, materials);
        testRefusals(dev, materials);
        runBeforeSceneTests(dev, materials);
    });
}
