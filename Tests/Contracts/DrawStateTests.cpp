// M3-H: several outputs, levels and layers as targets, custom blending, channels, depth comparison and stencil.
#include "ShadingSupport.hpp"

namespace {
using namespace m2btest;
using r::BlendFactor;
using r::PixelFormat;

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
        try {
            draw(dev, materials);
        } catch (const std::exception& e) { return e.what(); }
        return {};
    }
};

bool is(const std::vector<std::uint8_t>& rgba, std::uint32_t x, std::uint32_t y, std::array<int, 3> want, int tolerance = 2) {
    const auto p = pxAt(rgba, 32, x, y);
    for (int i = 0; i < 3; ++i)
        if (std::abs(int(p[i]) - want[i]) > tolerance) {
            std::cerr << "  " << x << ',' << y << " is " << int(p[0]) << ' ' << int(p[1]) << ' ' << int(p[2]) << ", expected " << want[0] << ' ' << want[1] << ' ' << want[2] << '\n';
            return false;
        }
    return true;
}

rr::ShaderSource passShader(std::string name, std::string code, std::vector<r::ShaderOutput> outputs = {}, std::vector<r::ShaderTexture> textures = {}) {
    rr::ShaderSource s;
    s.name = std::move(name);
    s.code = std::move(code);
    s.mode = rr::ShaderMode::Pass;
    s.outputs = std::move(outputs);
    s.textures = std::move(textures);
    return s;
}

rr::RenderPassDesc pass(std::string name, std::string shader, rr::PassSlot slot = rr::PassSlot::AfterTransparent) {
    rr::RenderPassDesc p;
    p.name = std::move(name);
    p.shader = std::move(shader);
    p.slot = slot;
    return p;
}

rr::RenderTargetDesc target(std::string name, PixelFormat format, std::uint32_t size = 32) {
    rr::RenderTargetDesc t;
    t.name = std::move(name);
    t.format = format;
    t.width = t.height = size;
    return t;
}

// Four outputs of different kinds in one pass; a second one reads them all.
void testOutputs(Device& dev, rr::Materials& materials) {
    using U = r::UniformType;
    ok(materials.compile(passShader("many", "Outputs effect(float2 uv) { Outputs o; o.color = float4(uv, 0.25, 1); o.height = 7.5; o.id = 3000000000u + uint(uv.x * 32); o.step = int2(-5, uv.y * 32); return o; }",
                                    {{"color", U::Vec4}, {"height", U::Float}, {"id", U::Uint}, {"step", U::IVec2}})));
    ok(materials.compile(passShader("check", R"(float4 effect(float2 uv) {
        int2 at = int2(uv * 32);
        bool right = all(abs(load_color(at) - float4(uv, 0.25, 1)) < 0.01) && abs(load_height(at).r - 7.5) < 0.001 && all(load_id(at) == uint4(3000000000u + at.x, 0, 0, 1)) &&
                     all(load_step(at) == int4(-5, at.y, 0, 1)) && all(load_kept(at) == uint4(9, 0, 4000000000u, 1));
        return right ? float4(0, 1, 0, 1) : float4(1, 0, 0, 1);
    })", {}, {{"color"}, {"height"}, {"id", r::TextureKind::UintFlat}, {"step", r::TextureKind::IntFlat}, {"kept", r::TextureKind::UintFlat}})));
    ok(materials.compile(passShader("nothing", "Outputs effect(float2 uv) { discard; Outputs o = (Outputs)0; return o; }", {{"kept", U::UVec4}})));
    Scene scene;
    auto& p = scene.options.pipeline;
    p.targets = {target("color", PixelFormat::RGBA16F), target("height", PixelFormat::R32F), target("id", PixelFormat::RGBA32UI), target("step", PixelFormat::RGBA16I), target("kept", PixelFormat::RGBA32UI)};
    auto many = pass("many", "many"), nothing = pass("nothing", "nothing"), check = pass("check", "check", rr::PassSlot::BeforePost);
    for (const auto& name : {"color", "height", "id", "step"}) many.outputs[name].target = name;
    nothing.outputs["kept"].target = "kept";
    nothing.outputs["kept"].clearColor = r::Color{9, 0, 4000000000.f, 1};
    for (const auto& t : p.targets) check.textures[t.name].target = t.name;
    p.passes = {many, nothing, check};
    const auto rgba = scene.draw(dev, materials);
    CHECK(is(rgba, 3, 3, {0, 255, 0}) && is(rgba, 28, 17, {0, 255, 0}));

    // The first output is the scene itself, half of it added to what is there; the other takes only red.
    ok(materials.compile(passShader("both", "Outputs effect(float2 uv) { Outputs o; o.scene = float4(source(uv).r, 1, 0, 0.5); o.mask = float4(1, 1, 1, 1); return o; }", {{"scene", U::Vec4}, {"mask", U::Vec4}})));
    ok(materials.compile(passShader("show", "float4 effect(float2 uv) { return float4(source(uv).rg, uv.x < 0.5 ? load_mask(int2(uv * 32)).g : load_mask(int2(uv * 32)).r, 1); }", {}, {{"mask"}})));
    Scene blended;
    blended.quad(Scene::plain({1, 0, 0, 1}), 1, 0);
    blended.options.pipeline.targets = {target("mask", PixelFormat::RGBA8)};
    auto both = pass("both", "both"), show = pass("show", "show", rr::PassSlot::BeforePost);
    both.outputs["scene"].blend = r::BlendMode::AlphaBlend;
    both.outputs["mask"] = {"mask", {}, 0, 0, r::Color{0, 0, 0, 0}, r::BlendMode::Opaque, {}, 1};
    show.textures["mask"].target = "mask";
    blended.options.pipeline.passes = {both, show};
    blended.options.antialias.samples = 1;
    const auto mixed = blended.draw(dev, materials);
    CHECK(is(mixed, 4, 16, {255, 186, 0}) && is(mixed, 28, 16, {255, 186, 255}));  // 0.5 with the final gamma.

    // What does not fit says so.
    const auto says = [&](auto change, const char* text) {
        Scene wrong;
        auto& w = wrong.options.pipeline;
        w = {};
        w.targets = p.targets;
        w.targets.push_back(target("small", PixelFormat::RGBA8, 8));
        w.passes = {many};
        change(w.passes[0]);
        const auto said = wrong.refusal(dev, materials);
        if (said.find(text) == said.npos) std::cerr << "  said: " << said << '\n';
        return said.find(text) != said.npos;
    };
    CHECK(says([](auto& q) { q.outputs.erase("id"); }, "many.outputs.id: say where this output goes"));
    CHECK(says([](auto& q) { q.outputs["extra"].target = "kept"; }, "declares no output of this name"));
    CHECK(says([](auto& q) { q.outputs["color"].target = "kept"; }, "the shader writes floating numbers and the target holds uint"));
    CHECK(says([](auto& q) { q.outputs["color"].target = "small"; }, "all outputs of a pass have one size"));
    CHECK(says([](auto& q) { q.outputs.clear(), q.shader = "show", q.outputTarget = "id"; }, "outputs: { id: \"uint\" }"));
    CHECK(says([](auto& q) { q.pixels.stencil.emplace(); }, "name a depthTarget"));
}

// The scene seen by six cameras on the faces of a cube, a pass into one level, and a material that reads both.
void testLayers(Device& dev, rr::Materials& materials) {
    ok(materials.compile(passShader("level", "float4 effect(float2 uv) { return float4(0, 0, 1, 1); }")));
    rr::ShaderSource look;
    look.name = "look";
    look.mode = rr::ShaderMode::Hooks;
    look.hooks = rr::ShaderHook::Surface;
    look.textures = {{"faces", r::TextureKind::Cube}, {"levels", r::TextureKind::Flat}};
    look.code = R"(void surface(inout Surface s, SurfaceContext ctx) {
        float3 a = sampleLevel_faces(float3(1, 0, 0), 0).rgb, b = sampleLevel_faces(float3(-1, 0, 0), 0).rgb;
        s.albedo = float4(s.uv.x < 0.5 ? a + b * float3(1, 0, 1) : load_levels(int2(0, 0), 1).rgb, 1);
    })";
    ok(materials.compile(look));
    for (const std::uint32_t samples : {1u, 4u}) {
        Scene scene;
        const auto texture = [&](r::TextureDimension dimension, std::uint32_t layers, bool mips, const char* name) {
            r::TextureData t;
            t.width = t.height = 16;
            t.dimension = dimension;
            t.layers = layers;
            t.format = PixelFormat::RGBA16F;
            t.srgb = false;
            t.mipmaps = mips;
            t.usage = r::TextureUsage::Sampled | r::TextureUsage::RenderTarget;
            return value(scene.tx.texture(t, name));
        };
        const auto faces = texture(r::TextureDimension::Cube, 6, false, "faces"), levels = texture(r::TextureDimension::Tex2D, 1, true, "levels");
        auto shown = Scene::plain({1, 1, 1, 1});
        shown.shader = "look";
        shown.textures["faces"].texture = faces;
        shown.textures["levels"].texture = levels;
        scene.quad(shown, 1, 0);
        scene.quad(Scene::plain({0, 1, 0, 1}), 1, 0, 40);  // What the camera of the first face sees.
        auto& passes = scene.options.pipeline.passes;
        for (std::uint32_t face = 0; face < 6; ++face) {
            auto p = pass("face" + std::to_string(face), "", rr::PassSlot::Offscreen);
            p.renderScene = true;
            p.renderSky = false;
            p.outputTexture = faces;
            p.outputLayer = face;
            p.clearColor = r::Color{face == 1 ? 1.f : 0.f, 0, 0, 1};
            p.camera.emplace();
            p.camera->world.origin = {face == 0 ? 40.f : 80.f, 0, 1};
            passes.push_back(p);
        }
        auto level = pass("level", "level", rr::PassSlot::Offscreen);
        level.outputTexture = levels;
        level.outputMip = 1;
        passes.push_back(level);
        scene.options.antialias.samples = samples;
        const auto rgba = scene.draw(dev, materials);
        CHECK(is(rgba, 8, 16, {255, 255, 0}) && is(rgba, 24, 16, {0, 0, 255}));
        passes.back().outputMip = 9;
        CHECK(scene.refusal(dev, materials).find("level 9 and layer 0 of a texture that has 5 and 1") != std::string::npos);
    }
}

void testMaterials(Device& dev, rr::Materials& materials) {
    for (const std::uint32_t samples : {1u, 4u}) {
        // The larger of both colours; then only green is written; then only where something is in front.
        Scene scene;
        scene.options.antialias.samples = samples;
        scene.quad(Scene::plain({1, 0, 0, 1}), 0.9f, 0);
        auto most = Scene::plain({0, 0, 1, 1});
        most.pixels.blend = r::BlendState{{BlendFactor::One, BlendFactor::One, r::BlendOp::Max}, {BlendFactor::One, BlendFactor::One, r::BlendOp::Max}};
        scene.quad(most, 0.3f, 1, -0.5f);
        auto green = Scene::plain({1, 1, 1, 1});
        green.pixels.channels = 2;
        scene.quad(green, 0.3f, 1, 0.5f);
        const auto rgba = scene.draw(dev, materials);
        CHECK(is(rgba, 8, 16, {255, 0, 255}) && is(rgba, 24, 16, {255, 255, 0}) && is(rgba, 16, 16, {255, 0, 0}));

        // A wall in front of a large square, which is seen through it in another colour, as is the outline of the wall.
        Scene hidden;
        hidden.options.antialias.samples = samples;
        auto wall = Scene::plain({1, 0, 0, 1});
        wall.pixels.stencil = r::StencilState{r::CompareOp::Always, 5, 255, 255, r::StencilOp::Keep, r::StencilOp::Keep, r::StencilOp::Replace};
        hidden.quad(wall, 0.5f, 1);
        auto behind = Scene::plain({0, 0, 1, 1});
        behind.pixels.depthCompare = r::CompareOp::Greater;
        behind.blend = r::BlendMode::AlphaBlend;
        hidden.quad(behind, 0.25f, 0);
        auto outline = Scene::plain({0, 1, 0, 1});
        outline.blend = r::BlendMode::AlphaBlend;
        outline.pixels.stencil = r::StencilState{r::CompareOp::NotEqual, 5};
        hidden.quad(outline, 0.75f, 2);
        const auto seen = hidden.draw(dev, materials);
        CHECK(is(seen, 16, 16, {0, 0, 255}) && is(seen, 10, 16, {255, 0, 0}) && is(seen, 6, 16, {0, 255, 0}) && is(seen, 1, 16, {0, 0, 0}));
    }
}

// Depth and stencil kept from one pass to the next, in the scene's image and in one of the game's own.
void testDepth(Device& dev, rr::Materials& materials) {
    ok(materials.compile(passShader("white", "float4 effect(float2 uv) { return float4(1, 1, 1, 1); }")));
    ok(materials.compile(passShader("side", "float4 effect(float2 uv) { return uv.x < 0.5 ? source(uv) : load_view(int2(uv * 32)); }", {}, {{"view"}})));
    Scene scene;
    auto marked = Scene::plain({1, 0, 0, 1});
    marked.pixels.stencil = r::StencilState{r::CompareOp::Always, 1, 255, 255, r::StencilOp::Keep, r::StencilOp::Keep, r::StencilOp::Replace};
    scene.quad(marked, 0.5f, 0);
    auto& p = scene.options.pipeline;
    p.targets = {target("view", PixelFormat::RGBA8), target("depth", PixelFormat::D32F)};
    auto view = pass("view", "");
    view.renderScene = true;
    view.outputTarget = "view";
    view.depthTarget = "depth";
    view.clearColor = r::Color{0, 0, 0, 1};
    view.camera.emplace();
    view.camera->world.origin = {0, 0, 5};
    view.camera->lens.orthographic = true;
    view.camera->lens.height = 2;
    // White wherever nothing was marked.
    auto around = pass("around", "white");
    around.after = {"view"};
    around.outputTarget = "view";
    around.depthTarget = "depth";
    around.pixels.stencil = r::StencilState{r::CompareOp::Equal, 0};
    auto also = pass("also", "white");
    also.attachSceneDepth = true;
    also.pixels.channels = 4;
    also.pixels.stencil = r::StencilState{r::CompareOp::Equal, 1};
    auto side = pass("side", "side", rr::PassSlot::BeforePost);
    side.textures["view"].target = "view";
    p.passes = {view, around, also, side};
    for (const std::uint32_t samples : {1u, 4u}) {
        scene.options.antialias.samples = samples;
        const auto rgba = scene.draw(dev, materials);
        CHECK(is(rgba, 2, 16, {0, 0, 0}) && is(rgba, 12, 16, {255, 0, 255}) && is(rgba, 20, 16, {255, 0, 0}) && is(rgba, 30, 16, {255, 255, 255}));
    }
    // A second look keeps the depth of the first, so nothing lies in front of it twice.
    auto again = view;
    again.name = "again";
    again.after = {"view"};
    again.clearDepth = false;
    again.clearColor = r::Color{0, 0, 1, 1};
    again.camera->world.origin.z = 6;  // The same square lies further away now.
    p.passes = {view, again, side};
    scene.options.antialias.samples = 4;
    const auto rgba = scene.draw(dev, materials);
    CHECK(is(rgba, 20, 16, {0, 0, 255}));
}
}  // namespace

int main(int argc, char** argv) {
    return onEveryAdapter("DrawStateTests", argc, argv, [](Device& dev, rr::Materials& materials) {
        testOutputs(dev, materials);
        testLayers(dev, materials);
        testMaterials(dev, materials);
        testDepth(dev, materials);
    });
}
