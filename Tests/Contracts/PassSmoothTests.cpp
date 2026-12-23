// What the engine does not move itself leaves no trail either: meshes written anew, vertices from buffers and Raw shaders.
// And passes that draw with the samples of the scene have its smooth edges.
#include "SmoothingTestSupport.hpp"

using namespace smoothingtest;

namespace {
using U = r::UniformType;

r::MaterialData bright(const char* shader = "") {
    r::MaterialData m;
    m.baseColor = {1, .9f, .3f, 1};
    m.unlit = true;
    m.shader = shader;
    if (m.shader == "raw_moving") m.uniforms["offset"] = r::UniformValue::fromFloat(0);
    return m;
}

void compile(rr::Materials& materials, const char* name, rr::ShaderMode mode, const char* code, std::vector<std::string> buffers = {}) {
    rr::ShaderSource s;
    s.name = name;
    s.mode = mode;
    if (mode == rr::ShaderMode::Hooks) s.hooks = rr::ShaderHook::Vertex;
    if (mode == rr::ShaderMode::Raw) s.uniforms = {{"offset", U::Float}};
    s.buffers = std::move(buffers);
    s.code = code;
    ok(materials.compile(s));
}

r::MeshData moved(float x) {
    auto quad = makeQuad(.5f, .5f);
    for (auto& p : quad.positions) p.x += x;
    return quad;
}

void testMotion(Device& dev, rr::Materials& materials) {
    compile(materials, "past_buffers", rr::ShaderMode::Hooks,
            "void vertex(inout VertexInput v, DrawContext ctx) { v.position.x += ctx.past ? asfloat(buffer_before.Load(0)) : asfloat(buffer_now.Load(0)); }\n", {"now", "before"});
    const std::string raw = R"(
struct Out { float4 position : SV_Position; };
float3 motion(uint vertex, uint instance) {
    bindMaterial(materialOf(instance));
    InstanceData t = instanceAt(instance);
    float4 p = float4(vertexAt(vertex, instance).position + float3(u.offset + makeEnvContext().time, 0, 0), 1);
    return float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p));
}
[shader("vertex")] Out vsMain(uint vertex : SV_VertexID, uint instance : SV_VulkanInstanceID) { Out o; o.position = project(motion(vertex, instance)); return o; }
[shader("fragment")] float4 fsMain(Out i) : SV_Target { return float4(1, 0.9, 0.3, 1); }
)";
    compile(materials, "raw_moving", rr::ShaderMode::Raw, raw.c_str());

    const auto run = [&](const char* name, r::MaterialData look, auto&& advance) {
        Scene s(dev, materials);
        const auto back = s.colour({.1f, .25f, .45f, 1}, "back"), stripes = s.colour({.2f, .5f, .3f, 1}, "stripes");
        s.item(back, {{0, 0, -4}, {}, {30, 30, 1}});
        for (int i = -4; i <= 4; ++i) s.item(stripes, {{float(i), 0, -3.9f}, turned(.1f), {.3f, 30, 1}});
        auto tx = s.res.begin();
        const auto now = value(tx.buffer({4, r::BufferUsage::Storage, std::vector<std::uint8_t>(4)}, "now")), before = value(tx.buffer({4, r::BufferUsage::Storage, std::vector<std::uint8_t>(4)}, "before"));
        const auto mesh = value(tx.mesh(moved(0), "moving"));
        if (look.shader == "past_buffers") look.buffers = {{"now", now}, {"before", before}};
        const auto material = value(tx.material(look, "bright"));
        ok(tx.commit());
        const auto e = value(s.world.create());
        ok(s.world.setTransform(e, {{-2, 0, 0}, turned(.2f), {1, 1, 1}}));
        ok(s.world.add(e, makeInst(mesh, material)));
        auto options = with(1, true, false);
        rr::Stats stats;
        Image image;
        std::shared_ptr<r::Frame> f;
        for (int i = 0; i < 12; ++i) {
            advance(s, mesh, material, now, before, e, .25f * float(i), options);
            image = s.draw(options, 1, f = s.frame(), &stats);
        }
        auto o = options;
        o.antialias = {};
        const auto truth = reduced(s.draw(o, 8, f), 8);
        const double off = difference(s.draw(o, 1, f), truth), error = difference(image, truth);
        std::cout << "  motion " << name << " " << error << " off " << off << '\n';
        CHECK(std::ranges::count(stats.passes, "motion") == 1);
        CHECK(error < .7 * off);
        // Once it rests the motion pass has nothing to draw, unless a hook may still move it.
        if (look.shader.empty()) {
            s.draw(options);
            s.draw(options, 1, {}, &stats);
            CHECK(std::ranges::count(stats.passes, "motion") == 0);
        }
    };
    run("mesh written anew", bright(), [](Scene& s, auto mesh, auto, auto, auto, auto, float x, auto&) {
        auto tx = s.res.begin();
        ok(tx.replace(mesh, moved(x)));
        ok(tx.commit());
    });
    run("buffers", bright("past_buffers"), [](Scene& s, auto, auto, auto now, auto before, auto, float x, auto&) {
        auto tx = s.res.begin();
        const float last = std::max(0.f, x - .25f);
        ok(tx.updateBuffer(now, 0, std::as_bytes(std::span(&x, 1))));
        ok(tx.updateBuffer(before, 0, std::as_bytes(std::span(&last, 1))));
        ok(tx.commit());
    });
    run("raw, transform", bright("raw_moving"), [](Scene& s, auto, auto, auto, auto, auto e, float x, auto&) { ok(s.world.setTransform(e, {{-2 + x, 0, 0}, turned(.2f), {1, 1, 1}})); });
    run("raw, time", bright("raw_moving"), [](Scene&, auto, auto, auto, auto, auto, float x, rr::Options& o) { o.time = x; });
    run("raw, uniform", bright("raw_moving"), [](Scene& s, auto, auto material, auto, auto, auto, float x, auto&) {
        auto tx = s.res.begin();
        auto m = bright("raw_moving");
        m.uniforms["offset"] = r::UniformValue::fromFloat(x);
        ok(tx.replace(material, m));
        ok(tx.commit());
    });
    run("raw, mesh", bright("raw_moving"), [](Scene& s, auto mesh, auto, auto, auto, auto, float x, auto&) {
        auto tx = s.res.begin();
        ok(tx.replace(mesh, moved(x)));
        ok(tx.commit());
    });
}

// A tilted blade that cuts through a quad, drawn by a pass or, for comparison, as a mesh.
void testSamples(Device& dev, rr::Materials& materials) {
    rr::ShaderSource blade;
    blade.name = "blade";
    blade.mode = rr::ShaderMode::Raw;
    blade.code = R"(
static const float3 corners[3] = { float3(-1.4, -1.1, -1.0), float3(1.7, -0.3, 1.0), float3(-0.2, 1.2, 0.4) };
struct Out { float4 position : SV_Position; };
[shader("vertex")] Out vsMain(uint vertex : SV_VertexID) { Out o; o.position = project(corners[vertex]); return o; }
[shader("fragment")] float4 fsMain(Out i) : SV_Target { return float4(0.9, 0.1, 0.05, 1); }
)";
    ok(materials.compile(blade));
    rr::ShaderSource dim;
    dim.name = "dim";
    dim.mode = rr::ShaderMode::Pass;
    dim.code = "float4 effect(float2 uv) { return float4(source(uv).rgb * (uv.x < 0.25 ? 0.5 : 1.0), 1); }\n";
    ok(materials.compile(dim));
    rr::ShaderSource show;
    show.name = "show";
    show.mode = rr::ShaderMode::Pass;
    show.textures = {{"image"}};
    show.code = "float4 effect(float2 uv) { return float4(sampleLevel_image(uv, 0).rgb, 1); }\n";
    ok(materials.compile(show));

    r::MeshData same;
    same.positions = {{-1.4f, -1.1f, -1}, {1.7f, -.3f, 1}, {-.2f, 1.2f, .4f}};
    same.normals.assign(3, {0, 0, 1});
    same.uvs.assign(3, {0, 0});
    same.indices = {0, 1, 2};
    r::MaterialData red;
    red.baseColor = {.9f, .1f, .05f, 1};
    red.unlit = true;
    red.cull = r::CullMode::None;

    const auto setUp = [&](Scene& s, bool mesh) {
        s.item(s.colour({.1f, .3f, .7f, 1}, "blue"), {{0, 0, 0}, turned(.35f), {2, 2, 1}});
        if (!mesh) return;
        auto tx = s.res.begin();
        const auto m = value(tx.mesh(same, "blade"));
        const auto material = value(tx.material(red, "red"));
        ok(tx.commit());
        const auto e = value(s.world.create());
        ok(s.world.setTransform(e, {}));
        ok(s.world.add(e, makeInst(m, material)));
    };
    const auto pass = [&](rr::PassSlot slot, bool smooth) {
        rr::RenderPassDesc p;
        p.name = "blade";
        p.shader = "blade";
        p.slot = slot;
        p.depthTarget = "sceneDepth";
        p.depthTest = p.depthWrite = true;
        p.multisample = smooth;
        return p;
    };
    for (const std::uint32_t samples : {4u, 1u}) {
        Scene reference(dev, materials);
        setUp(reference, true);
        const auto wanted = reference.draw(with(samples, false, false));
        for (const auto slot : {rr::PassSlot::AfterOpaque, rr::PassSlot::AfterTransparent, rr::PassSlot::BeforePost})
            for (const bool smooth : {true, false}) {
                Scene s(dev, materials);
                setUp(s, false);
                auto o = with(samples, false, false);
                o.pipeline.passes = {pass(slot, smooth)};
                const double error = difference(s.draw(o), wanted);
                std::cout << "  samples " << samples << (smooth ? " smooth " : " flat ") << error << '\n';
                CHECK(smooth || samples == 1 ? error < .4 : error > 2);
            }
    }

    // A pass over the whole picture in between: the samples follow it, and what is smooth afterwards stays so.
    {
        Scene s(dev, materials), reference(dev, materials);
        setUp(s, false);
        setUp(reference, true);
        auto o = with(4, false, false);
        rr::RenderPassDesc half;
        half.name = "dim";
        half.shader = "dim";
        half.slot = rr::PassSlot::AfterOpaque;
        auto later = pass(rr::PassSlot::AfterTransparent, true);
        o.pipeline.passes = {half, later};
        const auto image = s.draw(o), usual = reference.draw(with(4, false, false));
        CHECK(difference(image, usual, W * 5 / 8, 0) < 1.5);
        CHECK(difference(image, usual, 0, 0, W / 4 - 1) > 1);
    }
    // Into a target of its own: the same edges as in the scene, over black.
    {
        Scene s(dev, materials), reference(dev, materials);
        auto o = with(4, false, false);
        auto tx = reference.res.begin();
        const auto m = value(tx.mesh(same, "blade"));
        const auto material = value(tx.material(red, "red"));
        ok(tx.commit());
        const auto e = value(reference.world.create());
        ok(reference.world.setTransform(e, {}));
        ok(reference.world.add(e, makeInst(m, material)));
        o.clear = {0, 0, 0, 1};
        const auto wanted = reference.draw(o);
        auto p = pass(rr::PassSlot::BeforeOpaque, true);
        p.depthTarget.clear();
        p.depthTest = p.depthWrite = false;
        p.outputTarget = "own";
        rr::RenderTargetDesc own;
        own.name = "own";
        own.scale = 1;
        own.format = r::PixelFormat::RGBA16F;
        o.pipeline.targets = {own};
        rr::RenderPassDesc copy;
        copy.name = "show";
        copy.shader = "show";
        copy.slot = rr::PassSlot::AfterTransparent;
        copy.textures["image"].target = "own";
        o.pipeline.passes = {p, copy};
        CHECK(difference(s.draw(o), wanted) < .4);
        // Twice, without a clear the second time.
        auto again = p;
        again.name = "again";
        o.pipeline.passes = {p, again, copy};
        const auto refusal = [&] {
            try {
                s.draw(o);
            } catch (const std::exception& x) { return std::string(x.what()); }
            return std::string();
        };
        CHECK(refusal().find("clearColor") != std::string::npos);
        rr::RenderPassDesc reading;
        reading.name = "dim";
        reading.shader = "dim";
        reading.multisample = true;
        o.pipeline = {{}, {reading}};
        CHECK(refusal().find("reads the picture") != std::string::npos);
    }
}
}  // namespace

int main(int argc, char** argv) {
    return run(argc, argv, "PassSmoothTests", [](Device& device, rr::Materials& materials) {
        testMotion(device, materials);
        testSamples(device, materials);
    });
}
