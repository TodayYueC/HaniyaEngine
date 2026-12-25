// G03 renderer on haniya_gpu, offscreen on every usable adapter. These are the R08 FrameRender
// cases ported to the new backend:
// - GPU pick ids agree with CPU picking, including occlusion and non-pickable items;
// - moving an instance moves its pixels;
// - custom materials keep their last good version and report fallbacks;
// - the canvas does not depend on 3D;
// - independent cameras draw into their own viewports;
// - transparency mixes and textures keep the glTF orientation.
// New cases: mirrored (negative-scale) instances, double-sided materials, missing UVs and normals,
// alpha-mask cutoff, wrapper errors, and rejected targets and frames.
#include "GpuSupport.hpp"

#include <haniya/gpu/Shaders.hpp>
#include <haniya/render/Components.hpp>
#include <haniya/renderer/Renderer.hpp>
#include <haniya/text/Labels.hpp>

#include "../../Engine/Renderer/Graph.hpp"  // private: tested directly below

#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <memory>
#include <set>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using Pose = haniya::world::Transform;
using namespace gputest;

namespace {
constexpr std::uint32_t W = 160, H = 120;
constexpr float aspect = float(W) / H;

// A 1 x 1 pane facing +Z with glTF texture coordinates: (0, 0) is the image's top-left.
r::MeshData pane() {
    r::MeshData m;
    m.positions = {{-.5f, -.5f, 0}, {.5f, -.5f, 0}, {.5f, .5f, 0}, {-.5f, .5f, 0}};
    m.uvs = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

struct Scene {
    r::World world;
    r::Resources resources;
    r::MeshHandle quad;
    Scene() {
        ok(r::install(world));
        auto txn = resources.begin();
        quad = value(txn.mesh(pane(), "quad"));
        ok(txn.commit());
    }
    r::MeshHandle mesh(r::MeshData data, std::string name) {
        auto txn = resources.begin();
        auto h = value(txn.mesh(std::move(data), std::move(name)));
        ok(txn.commit());
        return h;
    }
    r::TextureHandle texture(r::TextureData data, std::string name) {
        auto txn = resources.begin();
        auto h = value(txn.texture(std::move(data), std::move(name)));
        ok(txn.commit());
        return h;
    }
    r::MaterialHandle material(r::MaterialData data, std::string name) {
        auto txn = resources.begin();
        auto h = value(txn.material(std::move(data), std::move(name)));
        ok(txn.commit());
        return h;
    }
    r::MaterialHandle flat(r::Color color, std::string name, std::string shader = "unlit") {
        r::MaterialData m;
        m.baseColor = color;
        m.shader = std::move(shader);
        if (color.a < 1)
            m.alpha = r::AlphaMode::Blend;
        return material(m, std::move(name));
    }
    r::EntityHandle place(Pose pose, r::MaterialHandle mat, r::MeshHandle with = {}, std::array<float, 4> params = {}, std::uint32_t layers = 1) {
        const auto e = value(world.create());
        ok(world.setTransform(e, pose));
        r::MeshInstance instance;
        instance.mesh = with ? with : quad;
        instance.materials[0] = mat;
        instance.params = params;
        instance.layers = layers;
        ok(world.add(e, instance));
        return e;
    }
    r::EntityHandle place(r::Vec3 at, float scale, r::MaterialHandle mat, std::array<float, 4> params = {}, std::uint32_t layers = 1) {
        return place(Pose{at, {}, {scale, scale, scale}}, mat, {}, params, layers);
    }
    r::EntityHandle camera(r::Vec3 at, r::Lens lens = {}) {
        const auto e = value(world.create());
        ok(world.setTransform(e, Pose{at, {}, {1, 1, 1}}));
        ok(world.add(e, lens));
        return e;
    }
    void light() { ok(world.add(value(world.create()), r::Light{})); }
    std::shared_ptr<const r::Frame> frame(std::uint64_t number) { return value(r::extract(world, resources, number)); }
};

// A colour or id image read back from the device; rows from the top.
struct Picture {
    std::vector<std::uint8_t> data;
    std::array<int, 3> at(std::uint32_t x, std::uint32_t y) const {
        const auto* p = &data[(std::size_t{y} * W + x) * 4];
        return {p[0], p[1], p[2]};
    }
    std::uint32_t id(std::uint32_t x, std::uint32_t y) const {
        std::uint32_t v;
        std::memcpy(&v, &data[(std::size_t{y} * W + x) * 4], 4);
        return v;
    }
    bool operator==(const Picture&) const = default;
};

bool is(std::array<int, 3> c, int red, int green, int blue, int tolerance = 2) {
    return std::abs(c[0] - red) <= tolerance && std::abs(c[1] - green) <= tolerance && std::abs(c[2] - blue) <= tolerance;
}

std::uint32_t pickOf(const r::Frame& frame, r::EntityHandle e) {
    for (const auto& item : frame.items)
        if (item.entity == e)
            return item.pick;
    throw std::runtime_error("entity not drawn");
}

// Pixel of a world point at z for a perspective camera at c looking down -Z (fov 60 degrees).
std::pair<std::uint32_t, std::uint32_t> pixel(r::Vec3 c, float x, float y, float z = 0) {
    const float t = std::tan(1.0471976f / 2), d = c.z - z;
    const float nx = (x - c.x) / d / t / aspect, ny = (y - c.y) / d / t;
    return {std::uint32_t((nx + 1) * .5f * W), std::uint32_t((1 - ny) * .5f * H)};
}
std::pair<float, float> ndc(std::uint32_t x, std::uint32_t y) {
    return {(float(x) + .5f) / W * 2 - 1, 1 - (float(y) + .5f) / H * 2};
}

// One cache per Resources: cache keys are handles of that store. Each case starts a fresh one.
struct Gpu {
    Device& device;
    rr::Materials& materials;
    rr::GpuDevice objects;
    std::unique_ptr<r::DeviceCache> cache;
    std::unique_ptr<rr::Renderer> renderer;
    std::set<std::uint64_t> flying;
    TextureHandle color, ids;
    Gpu(Device& d, rr::Materials& m) : device(d), materials(m), objects(d) {
        color = value(device.createTexture({W, H, Format::RGBA8Unorm, RenderTarget | CopySource, "colour"}));
        ids = value(device.createTexture({W, H, Format::R32Uint, RenderTarget | CopySource, "ids"}));
    }
    ~Gpu() {
        renderer.reset();
        cache.reset();
        device.destroy(color);
        device.destroy(ids);
    }
    void fresh() {
        renderer.reset();
        cache = std::make_unique<r::DeviceCache>(objects);
        renderer = std::make_unique<rr::Renderer>(device, objects, *cache, materials);
        flying.clear();
    }
    void prepare(const r::Frame& frame) {
        if (flying.insert(frame.key.frame).second)
            ok(cache->prepare(frame));
    }
    void complete(std::uint64_t frame, const r::Resources& resources) {
        for (auto f : flying)
            if (f <= frame)
                cache->complete(f, resources);
        std::erase_if(flying, [&](std::uint64_t f) { return f <= frame; });
    }
    rr::Stats draw(const r::Frame& frame, const rr::Options& options = {}) {
        prepare(frame);
        auto list = device.commands();
        auto stats = value(renderer->draw(frame, list, color, options));
        gputest::ok(device.submit(std::move(list)));
        return stats;
    }
    rr::Stats drawIds(const r::Frame& frame, const rr::Options& options = {}) {
        prepare(frame);
        auto list = device.commands();
        auto stats = value(renderer->drawIds(frame, list, ids, options));
        gputest::ok(device.submit(std::move(list)));
        return stats;
    }
    Picture picture() { return {value(device.read(color))}; }
    Picture idPicture() { return {value(device.read(ids))}; }
};

rr::Options black() {
    rr::Options o;
    o.clear = {0, 0, 0, 1};
    return o;
}

// Compares every interior pixel of the ID image with the CPU pick at its centre; edge pixels may
// differ by rasterization rules. Returns hit and empty pixel counts; throws on a disagreement.
std::pair<int, int> agree(const r::Frame& frame, const Picture& ids) {
    int hits = 0, misses = 0, errors = 0;
    for (std::uint32_t y = 1; y < H - 1; y += 2)
        for (std::uint32_t x = 1; x < W - 1; x += 2) {
            const auto id = ids.id(x, y);
            if (ids.id(x - 1, y) != id || ids.id(x + 1, y) != id || ids.id(x, y - 1) != id || ids.id(x, y + 1) != id)
                continue;
            const auto [nx, ny] = ndc(x, y);
            const auto cpu = frame.pick(0, nx, ny, aspect);
            const auto expected = std::holds_alternative<r::Hit>(cpu) ? std::get<r::Hit>(cpu).pick : 0u;
            if (expected != id)
                ++errors;
            (id ? hits : misses)++;
        }
    if (errors)
        throw std::runtime_error("GPU and CPU picking disagree on " + std::to_string(errors) + " pixels");
    return {hits, misses};
}

// Every interior pixel of the ID image names what the CPU picks there. Occlusion and
// non-pickable instances are reported the same way.
void pickAgreement(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto red = s.flat({1, 0, 0, 1}, "red", ""), blue = s.flat({0, 0, 1, 1}, "blue", "");
    std::vector<r::EntityHandle> grid;
    for (int row = 0; row < 5; ++row)
        for (int column = 0; column < 5; ++column)
            grid.push_back(s.place({column * 1.5f, row * 1.5f, 0}, 1, red));
    const auto front = s.place({3.4f, 3.4f, 1}, 1, red);  // Covers part of grid[12].
    const auto ghost = s.place({0, 0, 2}, 1.2f, blue);     // Visible but not pickable.
    s.world.find<r::MeshInstance>(ghost)->pickable = false;
    s.light();
    const r::Vec3 eye{3, 3, 12};
    s.camera(eye);
    auto frame = s.frame(1);
    gpu.drawIds(*frame);
    const auto ids = gpu.idPicture();
    const auto [hits, misses] = agree(*frame, ids);
    CHECK(hits > 150 && misses > 400);
    const auto [ox, oy] = pixel(eye, 3.2f, 3.2f, 1);
    CHECK(ids.id(ox, oy) == pickOf(*frame, front));
    const auto [nx, ny] = ndc(ox, oy);
    const auto all = frame->pickAll(0, nx, ny, aspect);
    CHECK(all.size() == 2 && all[0].entity == front && all[1].entity == grid[12]);
    const auto [gx, gy] = pixel(eye, .2f, .2f, 2);
    CHECK(ids.id(gx, gy) == pickOf(*frame, grid[0]));
    gpu.draw(*frame, black());
    const auto ghostColor = gpu.picture().at(gx, gy);
    std::cout << "  non-pickable pixel (" << gx << ", " << gy << "): RGB "
              << int(ghostColor[0]) << ", " << int(ghostColor[1]) << ", " << int(ghostColor[2]) << '\n';
    // Blue: the standard material adds a little white (dielectric) specular, so red is not zero.
    CHECK(ghostColor[2] > 100 && ghostColor[0] < 50 && ghostColor[0] == ghostColor[1]);
    gpu.complete(1, s.resources);
    std::cout << "  pick agreement: " << hits << " hit and " << misses << " empty pixels match the CPU\n";
}

// A moved instance moves its pixels; the earlier frame still draws the old position.
void animation(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto e = s.place({-2, 0, 0}, 1, s.flat({1, 0, 0, 1}, "red"));
    const r::Vec3 eye{0, 0, 8};
    s.camera(eye);
    auto first = s.frame(1);
    ok(s.world.setTransform(e, Pose{{2, 0, 0}, {}, {1, 1, 1}}));
    auto second = s.frame(2);
    const auto [ax, ay] = pixel(eye, -2, 0);
    const auto [bx, by] = pixel(eye, 2, 0);
    gpu.drawIds(*second);
    const auto ids = gpu.idPicture();
    CHECK(ids.id(ax, ay) == 0 && ids.id(bx, by) == pickOf(*second, e));
    gpu.draw(*first, black());
    const auto old = gpu.picture();
    CHECK(is(old.at(ax, ay), 255, 0, 0) && is(old.at(bx, by), 0, 0, 0));
    gpu.complete(2, s.resources);
}

// Compile errors name the user's line and keep the last good version; unknown names fall back to
// the standard material and are reported. Material and instance params reach the shader.
void customMaterials(Gpu& gpu) {
    gpu.fresh();
    auto& m = gpu.materials;
    const auto before = m.compilations();
    const auto broken = m.compile({"unlit", "float4 shade(Surface s) {\n    return s.albedo * missing;\n}", {}});
    CHECK(broken && broken->code == ErrorCode::Script && broken->path == "shader.unlit" &&
          broken->message.find("line 2") != std::string::npos);
    CHECK(m.compilations() == before + 1 && m.has("unlit"));
    const auto params = m.compile({"bad", "float4 shade(Surface s) { return s.albedo; }", {"a", "b", "c", "d", "e"}});
    CHECK(params && params->code == ErrorCode::OutOfRange);
    const auto name = m.compile({"bad", "float4 shade(Surface s) { return s.albedo; }", {"not-a-name"}});
    CHECK(name && name->code == ErrorCode::InvalidValue && !m.has("bad"));
    // A wrong signature fails where the engine calls it, which is reported as such.
    const auto wrapper = m.compile({"bad", "float3 shade(Surface s) { return s.albedo.rgb; }", {}});
    CHECK(wrapper && wrapper->code == ErrorCode::Script && wrapper->message.rfind("engine wrapper failed", 0) == 0 && !m.has("bad"));
    const auto quoted = m.compile({"a\"b", "float4 shade(Surface s) { return s.albedo; }", {}});
    CHECK(quoted && quoted->code == ErrorCode::InvalidValue);
    ok(m.compile({"mix", "float4 shade(Surface s) { return float4(strength, s.instance.y, s.instance.z, 1.0); }", {"strength"}}));

    Scene s;
    r::MaterialData mix;
    mix.shader = "mix";
    mix.params = {1, 0, 0, 0};
    const auto mixed = s.material(mix, "mix");
    s.place({-2, 0, 0}, 1, mixed, {0, 1, 0, 0});
    s.place({0, 0, 0}, 1, mixed, {0, 0, 1, 0});
    s.place({2, 0, 0}, 1, mixed, {0, 1, 0, 0});
    s.place({0, 2, 0}, 1, s.flat({1, 0, 0, 1}, "red"));  // Still the last good unlit.
    s.place({0, -2, 0}, 1, s.flat({.3f, .3f, .3f, 1}, "ghost", "ghost"));
    s.light();
    const r::Vec3 eye{0, 0, 8};
    s.camera(eye);
    auto frame = s.frame(1);
    const auto stats = gpu.draw(*frame, black());
    CHECK(stats.instances == 5 && stats.drawCalls == 3 && stats.fallbacks == std::vector<std::string>{"shader.ghost"});
    const auto p = gpu.picture();
    auto at = [&](float x, float y) {
        const auto [px, py] = pixel(eye, x, y);
        return p.at(px, py);
    };
    CHECK(is(at(-2, 0), 255, 255, 0) && is(at(0, 0), 255, 0, 255) && is(at(2, 0), 255, 255, 0));
    CHECK(is(at(0, 2), 255, 0, 0));
    const auto lit = at(0, -2);  // Standard lighting: grey, neither black nor full white.
    CHECK(lit[0] > 40 && lit[0] < 250 && lit[0] == lit[1]);
    gpu.complete(1, s.resources);
}

// Effects apply to the 3D image only, in order, and never to pick ids. A broken effect keeps the
// last good one; a missing one is left out and reported. Each runs as a render graph pass.
void effects(Gpu& gpu) {
    gpu.fresh();
    auto& m = gpu.materials;
    ok(m.compile(rr::EffectSource{"invert", "float4 effect(float2 uv) {\n    float4 c = source(uv);\n    return float4(1.0 - c.rgb, 1.0);\n}"}));
    const auto broken = m.compile(rr::EffectSource{"invert", "float4 effect(float2 uv) {\n    return nope;\n}"});
    CHECK(broken && broken->path == "shader.invert" && broken->message.find("line 2") != std::string::npos && m.hasEffect("invert"));
    CHECK(!m.has("invert"));  // effects and materials have separate names
    Scene s;
    // Upper-left placement shows the image is not flipped by the effect pass.
    const auto e = s.place({-2, 1.5f, 0}, 1, s.flat({1, 0, 0, 1}, "red"));
    const auto label = s.place({2, 1.5f, 0}, 1, s.flat({0, 1, 0, 1}, "label"));
    ok(s.world.add(label, r::Canvas{0, 0}));
    const r::Vec3 eye{0, 0, 8};
    s.camera(eye);
    auto frame = s.frame(1);
    const auto [x, y] = pixel(eye, -2, 1.5f);
    const auto [cx, cy] = pixel(eye, 2, 1.5f);
    auto options = black();
    CHECK(gpu.draw(*frame, options).passes == std::vector<std::string>{"frame"});
    const auto plain = gpu.picture();
    CHECK(is(plain.at(x, y), 255, 0, 0) && is(plain.at(W - x, H - y), 0, 0, 0) && is(plain.at(cx, cy), 0, 255, 0));
    // An exact centre read must not leak neighbouring colours. Fractional offsets
    // still use the linear sampler, including along a high-contrast edge.
    ok(m.compile(rr::EffectSource{"half", "float4 effect(float2 uv) { return source(uv + float2(0.5 * texel().x, 0)); }"}));
    options.effects = {"half"};
    gpu.draw(*frame, options);
    const auto shifted = gpu.picture();
    auto edge = x;
    while (edge + 1 < W && plain.at(edge + 1, y)[0] == 255)
        ++edge;
    CHECK(edge + 1 < W && is(plain.at(edge + 1, y), 0, 0, 0));
    CHECK(is(shifted.at(edge, y), 186, 0, 0));  // linear 0.5 encoded with gamma 2.2
    options.effects = {"invert"};
    const auto inverted = gpu.draw(*frame, options);
    CHECK((inverted.passes == std::vector<std::string>{"scene", "effect invert", "canvas"}));
    {
        const auto p = gpu.picture();
        // The 3D image is inverted; the canvas drawn after the effects is not.
        CHECK(is(p.at(x, y), 0, 255, 255) && is(p.at(W - x, H - y), 255, 255, 255) && is(p.at(cx, cy), 0, 255, 0));
    }
    options.effects = {"invert", "invert"};
    gpu.draw(*frame, options);
    CHECK(gpu.picture() == plain);
    options.effects = {"blur"};
    const auto stats = gpu.draw(*frame, options);
    CHECK(stats.fallbacks == std::vector<std::string>{"effect.blur"} && gpu.picture() == plain);
    // A non-black clear colour looks the same with and without effects that keep the image.
    ok(m.compile(rr::EffectSource{"copy", "float4 effect(float2 uv) { return source(uv); }"}));
    rr::Options grey;
    gpu.draw(*frame, grey);
    const auto direct = gpu.picture();
    grey.effects = {"copy"};
    gpu.draw(*frame, grey);
    const auto copied = gpu.picture();
    CHECK(is(copied.at(1, 1), direct.at(1, 1)[0], direct.at(1, 1)[1], direct.at(1, 1)[2], 1));
    options.effects = {"invert"};
    const auto idStats = gpu.drawIds(*frame, options);
    CHECK(idStats.passes == std::vector<std::string>{"ids"} && idStats.fallbacks.empty());
    const auto ids = gpu.idPicture();
    CHECK(ids.id(x, y) == pickOf(*frame, e) && ids.id(W - x, H - y) == 0);
    gpu.complete(1, s.resources);
}

// The canvas draws after 3D without depth, ordered by layer then order. A frame of canvas only
// looks the same with 3D off, and turning 3D off leaves the canvas untouched.
void canvas(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto a = s.place({0, 0, 0}, 4, s.flat({1, 0, 0, 1}, "red"));
    const auto b = s.place({2, 2, -5}, 4, s.flat({0, 1, 0, 1}, "green"));  // Behind a in depth.
    ok(s.world.add(a, r::Canvas{0, 0}));
    ok(s.world.add(b, r::Canvas{1, 0}));
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 12;
    s.camera({0, 0, 10}, lens);
    auto at = [](float x, float y) {
        return std::pair{std::uint32_t((x / (6 * aspect) + 1) * .5f * W), std::uint32_t((1 - y / 6) * .5f * H)};
    };
    auto options = black();
    auto flat = s.frame(1);
    CHECK(flat->canvasBegin == 0 && flat->items.size() == 2);
    gpu.draw(*flat, options);
    const auto with3D = gpu.picture();
    options.threeD = false;
    gpu.draw(*flat, options);
    CHECK(gpu.picture() == with3D);
    const auto [ox, oy] = at(1, 1);    // Both overlap: the higher layer wins.
    const auto [rx, ry] = at(-1, -1);  // Only a.
    CHECK(is(with3D.at(ox, oy), 0, 255, 0) && is(with3D.at(rx, ry), 255, 0, 0));
    gpu.drawIds(*flat);
    {
        const auto ids = gpu.idPicture();
        const auto [nx, ny] = ndc(ox, oy);
        CHECK(ids.id(ox, oy) == pickOf(*flat, b) && value(flat->pick(0, nx, ny, aspect)).entity == b);
        CHECK(ids.id(rx, ry) == pickOf(*flat, a));
    }
    // A 3D pane in front of the canvas in depth still draws under it.
    s.place({-1, -1, 5}, 6, s.flat({0, 0, 1, 1}, "blue"));
    auto mixed = s.frame(2);
    options.threeD = true;
    gpu.draw(*mixed, options);
    const auto [dx, dy] = at(-3.5f, -3.5f);  // Only d.
    {
        const auto both = gpu.picture();
        CHECK(is(both.at(rx, ry), 255, 0, 0) && is(both.at(ox, oy), 0, 255, 0) && is(both.at(dx, dy), 0, 0, 255));
    }
    options.threeD = false;
    gpu.draw(*mixed, options);
    {
        const auto flatOnly = gpu.picture();
        CHECK(is(flatOnly.at(dx, dy), 0, 0, 0) && is(flatOnly.at(ox, oy), 0, 255, 0) && is(flatOnly.at(rx, ry), 255, 0, 0));
    }
    options.threeD = true;
    options.canvas = false;
    gpu.draw(*mixed, options);
    {
        const auto noCanvas = gpu.picture();
        const auto [bx, by] = at(3, 3);  // Only b, which is canvas.
        CHECK(is(noCanvas.at(rx, ry), 0, 0, 255) && is(noCanvas.at(ox, oy), 0, 0, 255) && is(noCanvas.at(bx, by), 0, 0, 0));
    }
    gpu.complete(2, s.resources);
}

// Two cameras with their own viewports and layers; pick coordinates are relative to each view.
void viewports(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto left = s.place({0, 0, 0}, 2, s.flat({1, 0, 0, 1}, "red"), {}, 1);
    const auto right = s.place({0, 0, 0}, 2, s.flat({0, 1, 0, 1}, "green"), {}, 2);
    r::Lens a, b;
    a.viewport = {0, 0, .5f, 1};
    a.layers = 1;
    a.order = 1;
    b.viewport = {.5f, 0, .5f, 1};
    b.layers = 2;
    b.order = 0;
    const auto ca = s.camera({0, 0, 8}, a);
    const auto cb = s.camera({0, 0, 8}, b);
    auto frame = s.frame(1);
    CHECK(frame->views.size() == 2 && frame->views[0].camera == cb && frame->views[1].camera == ca);
    gpu.draw(*frame, black());
    {
        const auto p = gpu.picture();
        CHECK(is(p.at(W / 4, H / 2), 255, 0, 0) && is(p.at(3 * W / 4, H / 2), 0, 255, 0));
        CHECK(is(p.at(2, H / 2), 0, 0, 0) && is(p.at(W - 3, H / 2), 0, 0, 0));
    }
    gpu.drawIds(*frame);
    const auto ids = gpu.idPicture();
    CHECK(ids.id(W / 4, H / 2) == pickOf(*frame, left) && ids.id(3 * W / 4, H / 2) == pickOf(*frame, right));
    const float half = aspect / 2;
    CHECK(value(frame->pick(1, 0, 0, half)).entity == left && value(frame->pick(0, 0, 0, half)).entity == right);
    gpu.complete(1, s.resources);
}

// Opposite cameras see the same two panes in reverse order, with the same frame pick ids.
void blendedViewports(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    r::MaterialData glass;
    glass.shader = "unlit";
    glass.alpha = r::AlphaMode::Blend;
    glass.doubleSided = true;
    glass.baseColor = {1, 0, 0, .5f};
    const auto red = s.place({0, 0, 1}, 3, s.material(glass, "red"));
    glass.baseColor = {0, 0, 1, .5f};
    // Its centre is farther from both eyes by radial distance, but nearer the right camera in Z.
    const auto blue = s.place({6, 0, -1}, 16, s.material(glass, "blue"));
    r::Lens lens;
    lens.viewport = {0, 0, .5f, 1};
    s.camera({0, 0, 8}, lens);
    lens.viewport = {.5f, 0, .5f, 1};
    lens.order = 1;
    const auto back = s.camera({0, 0, -8}, lens);
    ok(s.world.setTransform(back, Pose{{0, 0, -8}, haniya::base::axisAngle({0, 1, 0}, 3.14159265f), {1, 1, 1}}));

    const auto frame = s.frame(1);
    CHECK(frame->views.size() == 2 && frame->blendedBegin == 0 && frame->canvasBegin == 2);
    const auto redId = pickOf(*frame, red), blueId = pickOf(*frame, blue);
    CHECK(blueId == 1 && redId == 2);
    gpu.draw(*frame, black());
    const auto p = gpu.picture();
    CHECK(is(p.at(W / 4, H / 2), 128, 0, 64));
    CHECK(is(p.at(3 * W / 4, H / 2), 64, 0, 128));
    gpu.drawIds(*frame);
    const auto ids = gpu.idPicture();
    CHECK(ids.id(W / 4, H / 2) == redId && ids.id(3 * W / 4, H / 2) == blueId);
    CHECK(value(frame->pick(0, 0, 0, aspect / 2)).pick == redId);
    CHECK(value(frame->pick(1, 0, 0, aspect / 2)).pick == blueId);
    CHECK(frame->item(redId)->entity == red && frame->item(blueId)->entity == blue);
    gpu.complete(1, s.resources);
}

// The camera of an interface leaves the scene alone, also while the interface is hidden and it sees nothing at all.
void hiddenInterface(Gpu& gpu) {
    for (const bool shown : {false, true}) {
        gpu.fresh();
        Scene s;
        const auto thing = s.place({0, 0, 0}, 3, s.flat({1, 0, 0, 1}, "red"));
        if (shown) s.place({0, 0, 5}, 1, s.flat({0, 0, 1, 1}, "marker"), {}, 2);
        r::Lens lens;
        lens.layers = 1;
        s.camera({0, 0, 8}, lens);
        lens.layers = 2;
        lens.order = 1;
        s.camera({0, 0, 8}, lens);
        const auto frame = s.frame(1);
        auto options = black();
        options.atmosphere.emplace();
        gpu.draw(*frame, options);
        const auto seen = gpu.picture().at(W / 2, H / 2);  // Tone mapped.
        CHECK(shown ? seen[2] > seen[0] + 100 : seen[0] > seen[2] + 100);
        gpu.drawIds(*frame);
        CHECK((gpu.idPicture().id(W / 2, H / 2) == pickOf(*frame, thing)) == !shown);
        gpu.complete(1, s.resources);
    }
}

// Blended surfaces draw after opaque ones without writing depth, so they mix with what is behind
// and vanish behind nearer opaque surfaces. Textures use glTF orientation and are decoded from sRGB.
void transparencyAndTextures(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    s.place({0, 0, 0}, 3, s.flat({1, 0, 0, 1}, "red"));
    const auto glass = s.place({0, 0, 1}, 1, s.flat({0, 0, 1, .5f}, "glass"));
    s.place({1, 0, -1}, 1, s.flat({0, 1, 0, .5f}, "hidden"));  // Behind the red pane.
    r::TextureData t;
    t.width = t.height = 2;
    t.filter = r::Filter::Nearest;
    t.pixels = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    r::MaterialData m;
    m.shader = "unlit";
    m.baseTexture = s.texture(t, "checker");
    s.place({-4, 0, 0}, 2, s.material(m, "board"));
    const r::Vec3 eye{0, 0, 10};
    s.camera(eye);
    auto frame = s.frame(1);
    CHECK(frame->textures.size() == 1);
    gpu.draw(*frame, black());
    const auto p = gpu.picture();
    const auto [gx, gy] = pixel(eye, 0, 0, 1);
    const auto mixed = p.at(gx, gy);
    CHECK(mixed[0] > 100 && mixed[0] < 160 && mixed[2] > 100 && mixed[2] < 160 && mixed[1] < 5);
    const auto [hx, hy] = pixel(eye, 1, 0, -1);
    CHECK(is(p.at(hx, hy), 255, 0, 0));
    auto quadrant = [&](float x, float y) {
        const auto [px, py] = pixel(eye, x, y);
        return p.at(px, py);
    };
    CHECK(is(quadrant(-4.5f, .5f), 255, 0, 0) && is(quadrant(-3.5f, .5f), 0, 255, 0));
    CHECK(is(quadrant(-4.5f, -.5f), 0, 0, 255) && is(quadrant(-3.5f, -.5f), 255, 255, 255));
    gpu.drawIds(*frame);
    const auto ids = gpu.idPicture();
    CHECK(ids.id(gx, gy) == pickOf(*frame, glass) && value(frame->pick(0, ndc(gx, gy).first, ndc(gx, gy).second, aspect)).entity == glass);
    gpu.complete(1, s.resources);
}

void normalMapping(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    r::TextureData map;
    map.width = map.height = 1;
    map.srgb = false;
    map.pixels = {255, 128, 128, 255};  // tangent +X
    r::MaterialData m;
    m.baseColor = {.6f, .6f, .6f, 1};
    const auto plain = s.material(m, "plain");
    m.normalTexture = s.texture(map, "tilted");
    const auto tilted = s.material(m, "mapped");
    map.pixels = {128, 128, 255, 255};
    m.normalTexture = s.texture(map, "flat");
    const auto flat = s.material(m, "flat normal");
    auto collapsed = pane();
    for (auto& uv : collapsed.uvs) uv.y = uv.x;
    const auto line = s.mesh(collapsed, "singular uv");
    collapsed.uvs.clear();
    const auto bare = s.mesh(collapsed, "no uv");
    s.place({-3, 0, 0}, 1, plain);
    s.place({-1.5f, 0, 0}, 1, flat);
    const auto mapped = s.place({0, 0, 0}, 1, tilted);
    s.place(Pose{{1.5f, 0, 0}, {}, {1, 1, 1}}, tilted, line);
    s.place(Pose{{3, 0, 0}, {}, {1, 1, 1}}, tilted, bare);
    s.place(Pose{{0, 1.5f, 0}, {}, {-1, 1, 1}}, tilted);
    const auto sun = value(s.world.create());
    ok(s.world.add(sun, r::Light{}));
    const r::Vec3 eye{0, 0, 6};
    s.camera(eye);
    auto options = black();
    options.ambient = {0, 0, 0};
    const auto frame = s.frame(1);
    gpu.draw(*frame, options);
    const auto front = gpu.picture();
    auto red = [&](const Picture& p, float x, float y = 0) {
        const auto [px, py] = pixel(eye, x, y);
        return p.at(px, py)[0];
    };
    const auto reference = red(front, -3);
    CHECK(reference > 160 && red(front, 0) < 40);
    for (float x : {-1.5f, 1.5f, 3.f})
        CHECK(std::abs(red(front, x) - reference) <= 2);
    gpu.drawIds(*frame);
    CHECK(gpu.idPicture().id(W / 2, H / 2) == pickOf(*frame, mapped));

    // Rotate the light toward +X: a mirrored instance has the opposite tangent.
    ok(s.world.setTransform(sun, Pose{{}, haniya::base::axisAngle({0, 1, 0}, 1.0471976f), {1, 1, 1}}));
    gpu.draw(*s.frame(2), options);
    const auto side = gpu.picture();
    CHECK(red(side, 0) > 160 && red(side, 0, 1.5f) == 0);
    CHECK(std::abs(red(side, -1.5f) - red(side, -3)) <= 3);  // neutral normal is linear data
    gpu.complete(2, s.resources);
}

void minification(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 7.5f;  // 16 pixels per pane, an 8x8 texel footprint
    s.camera({0, 0, 6}, lens);
    r::TextureData t;
    t.width = t.height = 128;
    for (unsigned i = 0; i < t.width * t.height; ++i) {
        // Level zero samples black at every pixel centre. Level three covers
        // exactly two bright columns out of eight, independent of phase.
        const std::uint8_t v = i % 8 < 2 ? 128 : 0;
        t.pixels.insert(t.pixels.end(), {v, v, v, 255});
    }
    auto place = [&](float x, const std::string& name) {
        r::MaterialData m;
        m.unlit = true;
        m.baseTexture = s.texture(t, name);
        s.place({x, 0, 0}, 1, s.material(m, name + " material"));
    };
    place(-3, "srgb");
    t.srgb = false;
    place(-1, "linear");
    t.filter = r::Filter::Nearest;
    place(1, "nearest");
    t.filter = r::Filter::Linear;
    t.format = r::PixelFormat::R8;
    t.pixels.resize(t.width * t.height);
    for (unsigned i = 0; i < t.pixels.size(); ++i) t.pixels[i] = i % 8 < 2 ? 128 : 0;
    place(3, "atlas");
    // Five texels per pixel along both axes reach the odd-width strip's 1x1 level; a stretched
    // footprint would leave the level to the device's anisotropic filter.
    // The last texel must contribute exactly one fifth, not be dropped.
    t.format = r::PixelFormat::RGBA8;
    t.width = 5;
    t.height = 1;
    t.pixels = {0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255, 255};
    auto strip = pane();
    for (auto& uv : strip.uvs) uv = {uv.x * 16, uv.y * 80};
    r::MaterialData odd;
    odd.unlit = true;
    odd.baseTexture = s.texture(t, "5x1");
    s.place(Pose{{0, 2, 0}, {}, {1, 1, 1}}, s.material(odd, "odd"), s.mesh(strip, "strip"));
    gpu.draw(*s.frame(1), black());
    const auto p = gpu.picture();
    // RGBA8Unorm output uses gamma 2.2. sRGB 128 decodes to ~0.216, UNORM to ~0.502.
    for (unsigned x = W / 2 - 6; x < W / 2 + 6; ++x) {
        CHECK(is(p.at(x - 48, H / 2), 68, 68, 68));
        CHECK(is(p.at(x - 16, H / 2), 99, 99, 99));
        CHECK(is(p.at(x + 16, H / 2), 0, 0, 0, 0));
        CHECK(is(p.at(x + 48, H / 2), 0, 0, 0, 0));
        CHECK(is(p.at(x, H / 2 - 32), 123, 123, 123));
    }
    gpu.complete(1, s.resources);
}

// Negative scale mirrors the winding: single-sided mirrored panes stay visible, pick like the
// CPU, light like their unmirrored twins, and split instanced runs by handedness.
void mirrored(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto grey = s.flat({.5f, .5f, .5f, 1}, "grey", "");
    const auto plain = s.place(Pose{{-1.5f, 0, 0}, {}, {1, 1, 1}}, grey);
    const auto flipped = s.place(Pose{{0, 0, 0}, {}, {-1, 1, 1}}, grey);
    const auto both = s.place(Pose{{1.5f, 0, 0}, {}, {-1, -1, 1}}, grey);  // two flips: not mirrored
    s.light();
    const r::Vec3 eye{0, 0, 6};
    s.camera(eye);
    auto frame = s.frame(1);
    const auto stats = gpu.draw(*frame, black());
    CHECK(stats.instances == 3 && stats.drawCalls == 3);  // plain | flipped | both: handedness splits runs
    const auto p = gpu.picture();
    const auto [ax, ay] = pixel(eye, -1.5f, 0);
    const auto [bx, by] = pixel(eye, 0, 0);
    const auto [cx, cy] = pixel(eye, 1.5f, 0);
    const auto reference = p.at(ax, ay);
    CHECK(reference[0] > 60 && is(p.at(bx, by), reference[0], reference[1], reference[2], 1) &&
          is(p.at(cx, cy), reference[0], reference[1], reference[2], 1));
    gpu.drawIds(*frame);
    const auto ids = gpu.idPicture();
    CHECK(ids.id(ax, ay) == pickOf(*frame, plain) && ids.id(bx, by) == pickOf(*frame, flipped) && ids.id(cx, cy) == pickOf(*frame, both));
    for (auto [x, y] : {std::pair{bx, by}, std::pair{cx, cy}}) {
        const auto [nx, ny] = ndc(x, y);
        CHECK(value(frame->pick(0, nx, ny, aspect)).pick == ids.id(x, y));
    }
    gpu.complete(1, s.resources);
}

// A pane turned away is culled when single-sided and drawn, lit on its back, when double-sided.
void doubleSided(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto away = haniya::base::axisAngle({0, 1, 0}, 3.14159265f);
    const auto single = s.place(Pose{{-1, 0, 0}, away, {1, 1, 1}}, s.flat({.8f, .8f, .8f, 1}, "single", ""));
    r::MaterialData m;
    m.baseColor = {.8f, .8f, .8f, 1};
    m.doubleSided = true;
    const auto twoSided = s.place(Pose{{1, 0, 0}, away, {1, 1, 1}}, s.material(m, "double"));
    const auto facing = s.place(Pose{{0, 1.5f, 0}, {}, {1, 1, 1}}, s.material(m, "double-front"));
    // The light shines along -Z, onto the camera-facing side, which is the back of the turned panes.
    s.light();
    const r::Vec3 eye{0, 0, 6};
    s.camera(eye);
    auto frame = s.frame(1);
    gpu.draw(*frame, black());
    const auto p = gpu.picture();
    const auto [sx, sy] = pixel(eye, -1, 0);
    const auto [dx, dy] = pixel(eye, 1, 0);
    const auto [fx, fy] = pixel(eye, 0, 1.5f);
    CHECK(is(p.at(sx, sy), 0, 0, 0));
    const auto back = p.at(dx, dy), front = p.at(fx, fy);
    CHECK(back[0] > 100 && is(back, front[0], front[1], front[2], 1));  // the back face is lit like a front face
    gpu.drawIds(*frame);
    const auto ids = gpu.idPicture();
    CHECK(ids.id(sx, sy) == 0 && ids.id(dx, dy) == pickOf(*frame, twoSided) && ids.id(fx, fy) == pickOf(*frame, facing));
    (void)single;
    gpu.complete(1, s.resources);
}

// A mesh without UVs samples texel (0, 0) everywhere; without normals it is lit by computed ones.
// Alpha-masked texels below the cutoff are not drawn and not picked.
void missingAttributesAndMask(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    r::MeshData bare;
    bare.positions = {{-.5f, -.5f, 0}, {.5f, -.5f, 0}, {.5f, .5f, 0}, {-.5f, .5f, 0}};
    bare.indices = {0, 1, 2, 0, 2, 3};
    const auto bareMesh = s.mesh(bare, "bare");
    r::TextureData t;
    t.width = t.height = 2;
    t.filter = r::Filter::Nearest;
    // Left column transparent, right column opaque; top-left texel red.
    t.pixels = {255, 0, 0, 0, 0, 255, 0, 255, 0, 0, 255, 0, 255, 255, 255, 255};
    const auto texture = s.texture(t, "mask");
    r::MaterialData plain;
    plain.shader = "unlit";
    plain.baseTexture = texture;
    const auto noUv = s.place(Pose{{-1.5f, 0, 0}, {}, {1, 1, 1}}, s.material(plain, "no-uv"), bareMesh);
    r::MaterialData masked = plain;
    masked.alpha = r::AlphaMode::Mask;
    const auto cut = s.place(Pose{{0, 0, 0}, {}, {1, 1, 1}}, s.material(masked, "masked"));
    r::MaterialData lit;
    lit.baseColor = {.6f, .6f, .6f, 1};
    s.place(Pose{{1.5f, 0, 0}, {}, {1, 1, 1}}, s.material(lit, "lit"), bareMesh);
    s.light();
    const r::Vec3 eye{0, 0, 5};
    s.camera(eye);
    auto frame = s.frame(1);
    gpu.draw(*frame, black());
    const auto p = gpu.picture();
    for (float x : {-1.8f, -1.2f})
        for (float y : {-.3f, .3f}) {
            const auto [px, py] = pixel(eye, x, y);
            CHECK(is(p.at(px, py), 255, 0, 0));  // texel (0, 0) everywhere
        }
    const auto [lx, ly] = pixel(eye, -.25f, .25f);  // masked away
    const auto [rx, ry] = pixel(eye, .25f, .25f);   // opaque green texel
    CHECK(is(p.at(lx, ly), 0, 0, 0) && is(p.at(rx, ry), 0, 255, 0));
    const auto [nx, ny] = pixel(eye, 1.5f, 0);
    CHECK(p.at(nx, ny)[0] > 100);  // computed normals face the light
    gpu.drawIds(*frame);
    const auto ids = gpu.idPicture();
    CHECK(ids.id(lx, ly) == 0 && ids.id(rx, ry) == pickOf(*frame, cut));
    const auto [ux, uy] = pixel(eye, -1.5f, 0);
    CHECK(ids.id(ux, uy) == pickOf(*frame, noUv));
    gpu.complete(1, s.resources);
}

// The resident scene copies only what changed: nothing for a still frame or a second pass, one
// record for a moved or added instance, and freed slots are reused.
void residentScene(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto red = s.flat({1, 0, 0, 1}, "red");
    std::vector<r::EntityHandle> panes;
    for (int i = 0; i < 6; ++i)
        panes.push_back(s.place({float(i) - 2.5f, 0, 0}, .8f, red));
    const r::Vec3 eye{0, 0, 8};
    s.camera(eye);
    auto first = s.frame(1);
    CHECK(gpu.draw(*first, black()).uploadedInstances == 6);
    CHECK(gpu.draw(*first, black()).uploadedInstances == 0);
    CHECK(gpu.drawIds(*first).uploadedInstances == 0);
    gpu.complete(1, s.resources);
    ok(s.world.setTransform(panes[2], Pose{{-.5f, 2, 0}, {}, {.8f, .8f, .8f}}));
    auto second = s.frame(2);
    CHECK(gpu.draw(*second, black()).uploadedInstances == 1);
    const auto [mx, my] = pixel(eye, -.5f, 2);
    const auto [ox, oy] = pixel(eye, -.5f, 0);
    CHECK(is(gpu.picture().at(mx, my), 255, 0, 0) && is(gpu.picture().at(ox, oy), 0, 0, 0));
    gpu.complete(2, s.resources);
    ok(s.world.destroy(panes[0]));
    auto third = s.frame(3);
    CHECK(gpu.draw(*third, black()).uploadedInstances == 0);  // a removed instance copies nothing
    const auto added = s.place({0, -2, 0}, .8f, red);
    auto fourth = s.frame(4);
    CHECK(gpu.draw(*fourth, black()).uploadedInstances == 1);  // takes the freed slot
    gpu.drawIds(*fourth);
    const auto [ax, ay] = pixel(eye, 0, -2);
    const auto [rx, ry] = pixel(eye, -2.5f, 0);
    CHECK(gpu.idPicture().id(ax, ay) == pickOf(*fourth, added) && gpu.idPicture().id(rx, ry) == 0);
    gpu.complete(4, s.resources);

    // Two ranges use the same slot. The second is wholly offscreen; its culling
    // bounds must not overwrite the first on a subsequent colour/ID pass.
    auto split = pane();
    for (auto p : pane().positions) split.positions.push_back(p + r::Vec3{100, 0, 0});
    split.uvs.clear();
    split.indices.insert(split.indices.end(), {4, 5, 6, 4, 6, 7});
    split.submeshes = {{0, 6, 0}, {6, 6, 0}};
    const auto two = s.place(Pose{{0, 0, 1}}, red, s.mesh(std::move(split), "two ranges"));
    r::FrameExtractor stream;
    auto fifth = value(stream.extract(s.world, s.resources, 5));
    CHECK(gpu.draw(*fifth, black()).uploadedInstances == 2);
    auto sixth = value(stream.extract(s.world, s.resources, 6));
    const auto still = gpu.drawIds(*sixth);
    CHECK(still.uploadedInstances == 0 && still.rebuiltInstances == 0);
    CHECK(gpu.idPicture().id(W / 2, H / 2) == pickOf(*sixth, two));
    ok(s.world.setTransform(two, Pose{{0, 0, 2}}));
    auto seventh = value(stream.extract(s.world, s.resources, 7));
    const auto moved = gpu.draw(*seventh, black());
    CHECK(moved.uploadedInstances == 2 && moved.rebuiltInstances == 2);
    CHECK(gpu.drawIds(*fifth).uploadedInstances == 2); // A non-successor requires reconciliation.
    {
        auto dropped = gpu.device.commands();
        CHECK(value(gpu.renderer->draw(*seventh, dropped, gpu.color, black())).uploadedInstances == 2);
    }
    CHECK(gpu.draw(*seventh, black()).uploadedInstances == seventh->items.size());
    gpu.complete(7, s.resources);
}

// Instances outside the frustum are culled on the GPU; instances crossing its edges, behind
// nearer ones or in a second view are kept. Picking still agrees with the CPU everywhere.
void culling(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto red = s.flat({1, 0, 0, 1}, "red", ""), green = s.flat({0, 1, 0, 1}, "green", "");
    for (int row = -12; row <= 12; ++row)
        for (int column = -16; column <= 16; ++column)
            s.place({column * 1.1f, row * 1.1f, 0}, 1, (row + column) % 2 ? red : green);
    s.place({0, 0, 20}, 1, red);  // behind the camera
    s.light();
    const r::Vec3 eye{.3f, .2f, 9};
    s.camera(eye);
    auto frame = s.frame(1);
    const auto stats = gpu.drawIds(*frame);
    CHECK(stats.instances == 826 && stats.drawCalls == 1);  // red and green share one pipeline
    const auto [hits, misses] = agree(*frame, gpu.idPicture());
    CHECK(hits > 2000);
    // Panes crossing the edge of the view are drawn: the border is mostly covered, and its corner
    // pixels agree with the CPU too.
    const auto ids = gpu.idPicture();
    int gpuBorder = 0, cpuBorder = 0;
    auto count = [&](std::uint32_t x, std::uint32_t y) {
        const auto [nx, ny] = ndc(x, y);
        gpuBorder += ids.id(x, y) != 0;
        cpuBorder += std::holds_alternative<r::Hit>(frame->pick(0, nx, ny, aspect));
    };
    for (std::uint32_t x = 0; x < W; ++x) {
        count(x, 0);
        count(x, H - 1);
    }
    for (std::uint32_t y = 1; y + 1 < H; ++y) {
        count(0, y);
        count(W - 1, y);
    }
    CHECK(cpuBorder > 200 && std::abs(gpuBorder - cpuBorder) <= 12);  // rasterization differs only at pane edges
    for (auto [x, y] : {std::pair{0u, 0u}, std::pair{W - 1, 0u}, std::pair{0u, H - 1}, std::pair{W - 1, H - 1}}) {
        const auto [nx, ny] = ndc(x, y);
        const auto cpu = frame->pick(0, nx, ny, aspect);
        CHECK(ids.id(x, y) == (std::holds_alternative<r::Hit>(cpu) ? std::get<r::Hit>(cpu).pick : 0u));
    }
    gpu.complete(1, s.resources);
    std::cout << "  culling: " << hits << " hit and " << misses << " empty pixels match the CPU with 826 candidates\n";
}

// The render graph runs needed passes in order, drops a pass nobody reads, shares one pooled
// texture between transients whose lifetimes do not overlap, and expires unused pool entries.
void renderGraph(Device& device) {
    namespace d = haniya::renderer::detail;
    d::TexturePool pool(device);
    auto target = value(device.createTexture({8, 8, Format::RGBA8Unorm, RenderTarget | CopySource, "graph target"}));
    const TextureDesc transient{8, 8, Format::RGBA16Float, RenderTarget | Sampled, "graph transient"};
    std::vector<TextureHandle> seen;
    auto clearInto = [&](d::Graph& g, d::GraphTexture t, std::array<float, 4> colour) {
        return [&, t, colour](CommandList& l) -> std::optional<Error> {
            seen.push_back(g[t]);
            l.beginPass({{{g[t], colour}}, std::nullopt});
            l.endPass();
            return std::nullopt;
        };
    };
    {
        d::Graph g;
        const auto out = g.import(target);
        const auto a = g.create(transient), b = g.create(transient), unused = g.create(transient);
        g.pass("a", {}, {a}, clearInto(g, a, {1, 0, 0, 1}));
        g.pass("unused", {}, {unused}, clearInto(g, unused, {0, 0, 1, 1}));
        g.pass("read a", {a}, {out}, clearInto(g, out, {0, 0, 0, 1}));
        g.pass("b", {}, {b}, clearInto(g, b, {0, 1, 0, 1}));  // starts after a's last use
        g.pass("read b", {b}, {out}, clearInto(g, out, {0, 1, 0, 1}));
        auto list = device.commands();
        const auto ran = value(g.execute(list, pool));
        CHECK((ran == std::vector<std::string>{"a", "read a", "b", "read b"}));
        CHECK(pool.size() == 1 && seen[0].index == seen[2].index && seen[0].generation == seen[2].generation);
        gputest::ok(device.submit(std::move(list)));
        CHECK(near(gputest::pixel(value(device.read(target)), 8, 3, 3), {0, 255, 0, 255}));
    }
    // Overlapping lifetimes need two textures.
    {
        d::Graph g;
        const auto out = g.import(target);
        const auto a = g.create(transient), b = g.create(transient);
        g.pass("a", {}, {a}, clearInto(g, a, {1, 0, 0, 1}));
        g.pass("b", {}, {b}, clearInto(g, b, {0, 1, 0, 1}));
        g.pass("both", {a, b}, {out}, clearInto(g, out, {0, 0, 0, 1}));
        auto list = device.commands();
        value(g.execute(list, pool));
        CHECK(pool.size() == 2);
        gputest::ok(device.submit(std::move(list)));
    }
    pool.endFrame();
    for (std::uint32_t i = 0; i <= d::TexturePool::keepFrames; ++i)
        pool.endFrame();
    CHECK(pool.size() == 0);
    gputest::ok(device.waitIdle());
    gputest::ok(device.destroy(target));
    std::cout << "  render graph: passes culled, transients shared and expired\n";
}

// A directional light with castShadows darkens the ground where opaque casters block it, without
// acne on lit ground. Casters that do not cast, alpha-masked texels, a light that does not cast
// and options.shadows = false leave the ground lit. The shadow pass runs before the frame; the ID
// pass draws no shadows.
void shadows(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const float pi = 3.14159265f;
    const auto facingUp = haniya::base::axisAngle({1, 0, 0}, -pi / 2);  // a pane facing +Y
    r::MaterialData groundMaterial;
    groundMaterial.baseColor = {.8f, .8f, .8f, 1};
    s.place(Pose{{0, 0, 0}, facingUp, {40, 40, 1}}, s.material(groundMaterial, "ground"));
    r::MaterialData casterMaterial;
    casterMaterial.baseColor = {.2f, .2f, .9f, 1};
    casterMaterial.doubleSided = true;
    s.place(Pose{{-3, 2, 0}, facingUp, {2, 2, 1}}, s.material(casterMaterial, "caster"));
    const auto ghost = s.place(Pose{{3, 2, 0}, facingUp, {2, 2, 1}}, s.material(casterMaterial, "no-shadow"));
    s.world.find<r::MeshInstance>(ghost)->castShadows = false;
    // A masked caster whose half at -x is transparent: only the +x half casts.
    r::TextureData half;
    half.width = 2;
    half.height = 1;
    half.filter = r::Filter::Nearest;
    half.pixels = {255, 255, 255, 0, 255, 255, 255, 255};
    r::MaterialData masked = casterMaterial;
    masked.alpha = r::AlphaMode::Mask;
    masked.baseTexture = s.texture(half, "half");
    s.place(Pose{{0, 2, -4}, facingUp, {2, 2, 1}}, s.material(masked, "masked"));
    // The sun shines down and towards +X at 45 degrees, so each shadow falls 2 units to the +X side
    // of its caster, where the camera above sees it.
    const auto sun = value(s.world.create());
    ok(s.world.setTransform(sun, Pose{{0, 10, 0}, haniya::base::axisAngle({0, 0, 1}, pi / 4) * facingUp, {1, 1, 1}}));
    r::Light light;
    light.castShadows = true;
    ok(s.world.add(sun, light));
    const auto camera = value(s.world.create());
    ok(s.world.setTransform(camera, Pose{{0, 20, 0}, facingUp, {1, 1, 1}}));  // looks down; image up is -Z
    ok(s.world.add(camera, r::Lens{}));
    auto ground = [](float x, float z) {
        const float t = std::tan(1.0471976f / 2), d = 20;
        return std::pair{std::uint32_t((x / d / t / aspect + 1) * .5f * W), std::uint32_t((1 - (-z) / d / t) * .5f * H)};
    };
    auto shade = [&](const Picture& p, float x, float z) {
        const auto [px, py] = ground(x, z);
        const auto c = p.at(px, py);
        return c[0] + c[1] + c[2];
    };
    auto frame = s.frame(1);
    const auto stats = gpu.draw(*frame, black());
    CHECK((stats.passes == std::vector<std::string>{"shadows", "frame"}));
    const auto p = gpu.picture();
    const int lit = shade(p, -6, 0);
    CHECK(shade(p, -1, 0) < lit * 6 / 10);                     // the caster's shadow
    CHECK(std::abs(shade(p, 6, 0) - lit) <= 3);               // a non-casting instance leaves none
    CHECK(std::abs(shade(p, 1.5f, -4) - lit) <= 3);           // masked-away half: light passes
    CHECK(shade(p, 2.5f, -4) < lit * 6 / 10);                 // opaque half: shadow
    for (float x : {-8.f, -5.f, 5.f, 8.f})                    // lit ground is even: no acne
        CHECK(std::abs(shade(p, x, 6) - lit) <= 3);
    const int dark = shade(p, -1, 0);
    // Without shadows, by option or by light, the shadowed spot is lit like the rest.
    auto off = black();
    off.shadows = false;
    CHECK(gpu.draw(*frame, off).passes == std::vector<std::string>{"frame"});
    CHECK(std::abs(shade(gpu.picture(), -1, 0) - lit) <= 3);
    s.world.find<r::Light>(sun)->castShadows = false;
    auto unshadowed = s.frame(2);
    CHECK(gpu.draw(*unshadowed, black()).passes == std::vector<std::string>{"frame"});
    CHECK(std::abs(shade(gpu.picture(), -1, 0) - lit) <= 3);
    CHECK(gpu.drawIds(*frame).passes == std::vector<std::string>{"ids"});
    gpu.complete(2, s.resources);
    std::cout << "  shadows: lit ground " << lit << ", shadowed " << dark << " (sum of 8-bit channels)\n";
}

// Clustered lighting gives the same picture as shading every pixel with every light: 96 coloured
// point lights and a spot light over a ground plane, some just outside the view, seen by a
// perspective and an orthographic camera.
void clusterOverflow(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    s.camera({0, 0, 6});
    s.place({0, 0, 0}, 5, s.flat({.5f, .5f, .5f, 1}, "receiver", ""));
    const auto counter = value(gpu.device.createBuffer({4, TransferDestination, Memory::Readback, "overflow"}));
    unsigned lights = 0;
    int greenBefore = 0;
    for (auto count : {0u, 31u, 32u, 64u}) {
        while (lights < count) {
            const auto e = value(s.world.create());
            ok(s.world.setTransform(e, Pose{{0, 0, 2}}));
            r::Light light;
            light.kind = r::LightKind::Point;
            light.range = 4;
            light.color = lights < 31 ? r::Vec3{1, 0, 0} : r::Vec3{0, 1, 0};
            light.intensity = lights == 31 ? 3.f : .01f;
            ok(s.world.add(e, light));
            ++lights;
        }
        auto frame = s.frame(count + 1);
        auto options = black();
        options.clusteredLights = false;
        gpu.draw(*frame, options);
        const auto reference = gpu.picture();
        options.clusteredLights = true;
        options.clusterOverflow = counter;
        gpu.draw(*frame, options);
        const auto pixels = gpu.picture();
        const auto bytes = value(gpu.device.read(counter));
        std::uint32_t overflow{};
        std::memcpy(&overflow, bytes.data(), sizeof overflow);
        CHECK((count > 31) == (overflow > 0));
        CHECK(pixels == reference);
        if (count == 31) greenBefore = pixels.at(W/2, H/2)[1];
        if (count == 32) CHECK(pixels.at(W/2, H/2)[1] > greenBefore);
        gpu.complete(count + 1, s.resources);
    }
    ok(gpu.device.destroy(counter));
}

void clusteredLights(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const float pi = 3.14159265f;
    const auto facingUp = haniya::base::axisAngle({1, 0, 0}, -pi / 2);
    r::MaterialData groundMaterial;
    groundMaterial.baseColor = {.7f, .7f, .7f, 1};
    groundMaterial.roughness = .5f;
    s.place(Pose{{0, 0, 0}, facingUp, {60, 60, 1}}, s.material(groundMaterial, "ground"));
    for (int row = 0; row < 8; ++row)
        for (int column = 0; column < 12; ++column) {
            const auto e = value(s.world.create());
            ok(s.world.setTransform(e, Pose{{column * 2.2f - 12.1f, .6f, row * 2.2f - 7.7f}, {}, {1, 1, 1}}));
            r::Light l;
            l.kind = r::LightKind::Point;
            l.color = {float(column % 3 == 0), float(column % 3 == 1), float(row % 2 == 0 || column % 3 == 2)};
            l.intensity = 2;
            l.range = 2.5f;
            ok(s.world.add(e, l));
        }
    const auto spot = value(s.world.create());
    ok(s.world.setTransform(spot, Pose{{2, 4, 2}, facingUp, {1, 1, 1}}));
    r::Light cone;
    cone.kind = r::LightKind::Spot;
    cone.range = 8;
    cone.intensity = 3;
    ok(s.world.add(spot, cone));
    const auto camera = value(s.world.create());
    ok(s.world.setTransform(camera, Pose{{0, 12, 0}, facingUp, {1, 1, 1}}));
    r::Lens lens;
    ok(s.world.add(camera, lens));
    auto compare = [&](std::uint64_t number) {
        auto frame = s.frame(number);
        rr::Options brute = black(), clustered = black();
        brute.clusteredLights = false;
        gpu.draw(*frame, brute);
        const auto reference = gpu.picture();
        gpu.draw(*frame, clustered);
        const auto picture = gpu.picture();
        int worst = 0, lit = 0, darkest = 765;
        for (std::uint32_t y = 0; y < H; ++y)
            for (std::uint32_t x = 0; x < W; ++x) {
                const auto a = reference.at(x, y);
                darkest = std::min(darkest, a[0] + a[1] + a[2]);
            }
        for (std::uint32_t y = 0; y < H; ++y)
            for (std::uint32_t x = 0; x < W; ++x) {
                const auto a = reference.at(x, y), b = picture.at(x, y);
                for (int c = 0; c < 3; ++c)
                    worst = std::max(worst, std::abs(a[c] - b[c]));
                lit += a[0] + a[1] + a[2] > darkest + 60;  // clearly lit by a point or spot light
            }
        CHECK(worst <= 1 && lit > int(W * H) / 6);
        gpu.complete(number, s.resources);
        return lit;
    };
    const auto perspective = compare(1);
    s.world.find<r::Lens>(camera)->orthographic = true;
    s.world.find<r::Lens>(camera)->height = 16;
    const auto orthographic = compare(2);
    std::cout << "  clustered lights: 97 lights match the reference (" << perspective << " and " << orthographic << " lit pixels)\n";
}

// Diagnostic workload, separate from the baked tile colours in the S3 timing run.
void movingCanvasLight(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 6;
    s.camera({0,0,6}, lens);
    const auto tile = s.place({0,0,0}, 8, s.material({}, "lit tile"));
    ok(s.world.add(tile, r::Canvas{}));
    r::Light light;
    light.kind = r::LightKind::Point;
    light.range = 2;
    light.intensity = 3;
    light.color = {1,.25f,.1f};
    const auto lamp = value(s.world.create());
    ok(s.world.add(lamp,light));
    r::FrameExtractor extractor;
    for (int i = 0; i < 2; ++i) {
        ok(s.world.setTransform(lamp,Pose{{i ? 2.f : -2.f,0,1}}));
        auto frame = value(extractor.extract(s.world,s.resources,i+1));
        auto options = black();
        options.ambient = {0,0,0};
        options.threeD = false;
        const auto stats = gpu.draw(*frame,options);
        CHECK(stats.drawCalls == 1 && stats.uploadedInstances == std::size_t(i == 0));
        const auto image = gpu.picture();
        CHECK(image.at(i ? 120 : 40,60)[0] > 100 && image.at(i ? 40 : 120,60)[0] == 0);
        options.clusteredLights = false;
        gpu.draw(*frame,options);
        CHECK(gpu.picture() == image);
        gpu.drawIds(*frame);
        CHECK(gpu.idPicture().id(80,60) == pickOf(*frame,tile));
        gpu.complete(i+1,s.resources);
    }
}

// Canvas sprites of different materials on one mesh draw as one instanced call and still stack by
// layer; translucent panes of different colours likewise share a draw and keep back-to-front order.
void batching2D(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    std::vector<r::EntityHandle> sprites;
    const r::Color colours[4] = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 0, 1}};
    for (int i = 0; i < 8; ++i) {
        // Each sprite overlaps the previous one by half; a higher layer must cover a lower one.
        const auto e = s.place({float(i) * .5f - 2, 0, float(-i)}, 1, s.flat(colours[i % 4], "sprite" + std::to_string(i)));
        ok(s.world.add(e, r::Canvas{i, 0}));
        sprites.push_back(e);
    }
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 6;
    s.camera({0, 0, 10}, lens);
    auto frame = s.frame(1);
    const auto stats = gpu.draw(*frame, black());
    CHECK(stats.drawCalls == 1 && stats.instances == 8);
    const auto p = gpu.picture();
    auto at = [](float x, float y) {
        return std::pair{std::uint32_t((x / (3 * aspect) + 1) * .5f * W), std::uint32_t((1 - y / 3) * .5f * H)};
    };
    for (int i = 0; i < 8; ++i) {
        // The right half of sprite i is covered by sprite i + 1, except for the last one.
        const auto [x, y] = at(float(i) * .5f - 2 - .25f, 0);
        const auto expected = colours[i % 4];
        CHECK(is(p.at(x, y), int(expected.r * 255), int(expected.g * 255), int(expected.b * 255)));
    }
    const auto idStats = gpu.drawIds(*frame);
    CHECK(idStats.drawCalls == 1);
    const auto ids = gpu.idPicture();
    for (int i = 0; i < 8; ++i) {
        const auto [x, y] = at(float(i) * .5f - 2 - .25f, 0);
        CHECK(ids.id(x, y) == pickOf(*frame, sprites[i]));
    }
    gpu.complete(1, s.resources);
    // Two translucent panes of different colours in front of a white wall: one draw, and the
    // nearer pane's colour dominates where they overlap.
    Scene t;
    t.place({0, 0, -1}, 4, t.flat({1, 1, 1, 1}, "wall"));
    t.place({-.25f, 0, 0}, 1, t.flat({1, 0, 0, .6f}, "red glass"));
    t.place({.25f, 0, 1}, 1, t.flat({0, 0, 1, .6f}, "blue glass"));
    const r::Vec3 eye{0, 0, 8};
    t.camera(eye);
    gpu.fresh();
    auto glass = t.frame(1);
    const auto glassStats = gpu.draw(*glass, black());
    CHECK(glassStats.drawCalls == 2);  // the wall, then both panes
    const auto [ox, oy] = pixel(eye, 0, 0, .5f);
    const auto overlap = gpu.picture().at(ox, oy);
    CHECK(overlap[2] > overlap[0] + 40);
    gpu.complete(1, t.resources);
}

// D-005: labels are glyph meshes with the distance-field atlas material. Mixed Latin and Chinese
// text draws on the canvas between two sprites by layer, unlit and antialiased; GPU picking of
// glyph cells matches the CPU; unchanged labels are not laid out again; new glyphs replace the
// atlas; removing a label removes its instance.
void labels(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    ok(haniya::text::install(s.world));
    auto library = value(haniya::text::Library::create());
    const auto sans = value(library->loadFile(HANIYA_FONT_SANS));
    const auto chinese = value(library->loadFile(HANIYA_FONT_SANS_SC));
    CHECK(!library->fallbacks(sans, {chinese}));
    auto labels = value(haniya::text::Labels::create(*library, s.resources));
    const auto back = s.place({0, 0, 0}, 20, s.flat({0, 0, .2f, 1}, "backdrop"));
    ok(s.world.add(back, r::Canvas{0, 0}));
    const auto cover = s.place({2.5f, 0, 0}, 1.5f, s.flat({1, 0, 0, 1}, "cover"));
    ok(s.world.add(cover, r::Canvas{2, 0}));
    const auto text = value(s.world.create());
    ok(s.world.setTransform(text, Pose{{-3, -.35f, 0}, {}, {1, 1, 1}}));
    haniya::text::Label label;
    label.text = "Haniya \xe4\xb8\x96\xe7\x95\x8c";  // "Haniya 世界"
    label.size = 1.2f;
    ok(s.world.add(text, label));
    ok(s.world.add(text, r::Canvas{1, 0}));
    r::Lens lens;
    lens.orthographic = true;
    lens.height = 6;
    s.camera({0, 0, 10}, lens);
    ok(labels->update(s.world));
    CHECK(labels->skipped().empty() && labels->stats().labels == 1 && labels->stats().rebuilt == 1 && labels->stats().atlases == 1);
    auto frame = s.frame(1);
    const auto stats = gpu.draw(*frame, black());
    CHECK(stats.drawCalls == 3);
    const auto p = gpu.picture();
    auto toPixel = [](float x, float y) {
        return std::pair{std::uint32_t((x / (3 * aspect) + 1) * .5f * W), std::uint32_t((1 - y / 3) * .5f * H)};
    };
    // Inside the label's box: white glyph pixels, backdrop between them, edges in between; the
    // red cover (layer 2) hides the end of the text.
    const auto [x0, y0] = toPixel(-3, .9f);
    const auto [x1, y1] = toPixel(1.7f, -.6f);
    int glyph = 0, backdrop = 0, edge = 0;
    for (auto y = y0; y < y1; ++y)
        for (auto x = x0; x < x1; ++x) {
            const auto c = p.at(x, y);
            if (is(c, 255, 255, 255, 3))
                ++glyph;
            else if (is(c, 0, 0, 124, 4))  // linear 0.2, encoded
                ++backdrop;
            else if (c[0] == c[1] && c[2] > c[0])
                ++edge;
        }
    const auto [cx, cy] = toPixel(2.5f, 0);
    CHECK(glyph > 150 && backdrop > glyph && edge > 50 && is(p.at(cx, cy), 255, 0, 0));
    gpu.drawIds(*frame);
    const auto [hits, misses] = agree(*frame, gpu.idPicture());
    CHECK(hits > 300);
    const auto [hx, hy] = toPixel(-2.7f, .3f);  // inside the H
    const auto [nx, ny] = ndc(hx, hy);
    CHECK(value(frame->pick(0, nx, ny, aspect)).entity == text && gpu.idPicture().id(hx, hy) == pickOf(*frame, text));
    gpu.complete(1, s.resources);
    // Nothing changed: no layout. A colour change goes to the instance only.
    s.world.find<haniya::text::Label>(text)->color = {1, 1, 0, 1};
    ok(labels->update(s.world));
    CHECK(labels->stats().rebuilt == 0 && labels->stats().atlases == 1 && s.world.find<r::MeshInstance>(text)->tint.b == 0);
    // New characters go into the same texture, and the material stays.
    const auto oldMaterial = labels->material();
    s.world.find<haniya::text::Label>(text)->text = "Vulkan \xe6\x96\x87\xe5\xad\x97";  // "Vulkan 文字"
    ok(labels->update(s.world));
    CHECK(labels->stats().rebuilt == 1 && labels->stats().atlases == 2 && s.resources.material(oldMaterial) && labels->material() == oldMaterial &&
          s.world.find<r::MeshInstance>(text)->materials[0] == labels->material());
    frame = s.frame(2);
    gpu.draw(*frame, black());
    const auto yellow = gpu.picture();
    int yellowGlyph = 0;
    for (auto y = y0; y < y1; ++y)
        for (auto x = x0; x < x1; ++x)
            yellowGlyph += is(yellow.at(x, y), 255, 255, 0, 3);
    CHECK(yellowGlyph > 150);
    gpu.complete(2, s.resources);
    // A run of labels has one draw per compatible layer, not one per label.
    // The original glyph must retain its own ID even when the following labels share the draw.
    std::vector<r::EntityHandle> others;
    haniya::text::Label shortText;
    shortText.text = "Hi";
    shortText.size = .1f;
    for (int i = 0; i < 1999; ++i) {
        const auto e = value(s.world.create());
        ok(s.world.setTransform(e, Pose{{(i % 50) * .15f - 3.8f, (i / 50) * .04f + 1, 0}}));
        ok(s.world.add(e, shortText));
        ok(s.world.add(e, r::Canvas{1, 0}));
        others.push_back(e);
    }
    ok(labels->update(s.world));
    CHECK(labels->stats().labels == 2000);
    auto many = s.frame(3);
    CHECK(gpu.draw(*many, black()).drawCalls == 3);
    CHECK(gpu.drawIds(*many).drawCalls == 3);
    const auto picture = gpu.idPicture();
    const auto firstOther = pickOf(*many, others.front());
    const auto originalId = pickOf(*many, text), coverId = pickOf(*many, cover);
    CHECK(firstOther != originalId);
    bool foundOther = false, foundOriginal = false;
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x) {
            auto id = picture.id(x, y);
            foundOriginal |= id == originalId;
            foundOther |= id >= firstOther && id < coverId;
        }
    CHECK(foundOriginal && foundOther);
    gpu.complete(3, s.resources);
    for (auto e : others) ok(s.world.destroy(e));
    ok(labels->update(s.world));
    CHECK(!library->fallbacks(sans, {}));
    ok(labels->update(s.world));
    CHECK(labels->stats().rebuilt == 1);
    CHECK(!library->fallbacks(sans, {}));
    ok(labels->update(s.world));
    CHECK(labels->stats().rebuilt == 0);
    auto& current = *s.world.find<haniya::text::Label>(text);
    const auto layers = current.layers;
    current.layers = 0;
    ok(labels->update(s.world));
    CHECK(labels->skipped().size() == 1 && s.world.find<r::MeshInstance>(text)->layers == layers);
    current.layers = layers;

    // A bad label is reported and keeps its mesh; removing the label removes its instance.
    s.world.find<haniya::text::Label>(text)->text = "\xff";
    ok(labels->update(s.world));
    CHECK(labels->skipped().size() == 1 && labels->skipped()[0].error.code == r::ErrorCode::InvalidValue && s.world.has<r::MeshInstance>(text));
    ok(s.world.remove<haniya::text::Label>(text));
    ok(labels->update(s.world));
    CHECK(!s.world.has<r::MeshInstance>(text) && labels->stats().labels == 0);
    // Exhaust material slots after staging both mesh and atlas. Retrying identical input
    // must create a live mesh, not reuse the rolled-back handle.
    r::Limits limits;
    limits.resources = 1;
    r::Resources limited(limits);
    auto retry = value(haniya::text::Labels::create(*library, limited));
    auto tx = limited.begin();
    const auto blocker = value(tx.material(r::MaterialData{}, "blocker"));
    ok(tx.commit());
    ok(s.world.add(text, label));
    CHECK(retry->update(s.world).has_value());
    CHECK(!s.world.has<r::MeshInstance>(text) && limited.stats().meshes == 0 && limited.stats().textures == 0);
    ok(limited.release(blocker));
    ok(retry->update(s.world));
    CHECK(retry->stats().rebuilt == 1 && s.world.has<r::MeshInstance>(text));
    CHECK(limited.mesh(s.world.find<r::MeshInstance>(text)->mesh));
    s.world.find<haniya::text::Label>(text)->text.clear();
    ok(retry->update(s.world));
    CHECK(!s.world.has<r::MeshInstance>(text) && limited.stats().meshes == 0);
    std::cout << "  labels: " << glyph << " glyph, " << edge << " edge pixels; " << hits << " picked pixels agree\n";
}

// Wrong targets and unprepared frames are rejected before anything is recorded.
void rejections(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    s.place({0, 0, 0}, 1, s.flat({1, 0, 0, 1}, "red"));
    s.camera({0, 0, 8});
    auto frame = s.frame(1);
    {
        auto list = gpu.device.commands();
        CHECK(codeOf(gpu.renderer->draw(*frame, list, gpu.color)) == ErrorCode::StaleHandle);  // not prepared
    }
    gpu.prepare(*frame);
    {
        auto list = gpu.device.commands();
        CHECK(codeOf(gpu.renderer->draw(*frame, list, gpu.ids)) == ErrorCode::InvalidValue);
        CHECK(codeOf(gpu.renderer->drawIds(*frame, list, gpu.color)) == ErrorCode::InvalidValue);
        auto sampled = value(gpu.device.createTexture({4, 4, Format::RGBA8Unorm, Sampled | CopyDestination, "sampled"}));
        CHECK(codeOf(gpu.renderer->draw(*frame, list, sampled)) == ErrorCode::InvalidValue);
        CHECK(codeOf(gpu.renderer->draw(*frame, list, TextureHandle{})) == ErrorCode::StaleHandle);
        gputest::ok(gpu.device.destroy(sampled));
    }
    gpu.complete(1, s.resources);
}

// Not asserted: frame cost for 10 000 instances that share or differ in params.
void throughput(Gpu& gpu, std::ostream* samples = nullptr) {
    gpu.fresh();
    Scene s;
    const auto m = s.flat({1, 0, 0, 1}, "red", "");
    std::vector<r::EntityHandle> all;
    for (int i = 0; i < 10000; ++i)
        all.push_back(s.place({float(i % 100) - 50, float(i / 100) - 50, 0}, .8f, m));
    s.light();
    s.camera({0, 0, 90});
    for (int variant = 0; variant < 2; ++variant) {
        if (variant)
            for (std::size_t i = 0; i < all.size(); ++i)
                s.world.find<r::MeshInstance>(all[i])->params = {float(i), 0, 0, 0};
        auto frame = s.frame(std::uint64_t(variant) + 1);
        gpu.prepare(*frame);
        rr::Stats stats;
        double best = 1e9;
        using Clock = std::chrono::steady_clock;
        auto ms = [](Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
        for (int run = samples ? -20 : 0; run < (samples ? 200 : 5); ++run) {
            const auto start = Clock::now();
            auto list = gpu.device.commands();
            stats = value(gpu.renderer->draw(*frame, list, gpu.color));
            const auto recorded = Clock::now();
            const auto ticket = gputest::ok(gpu.device.submit(std::move(list)));
            const auto submitted = Clock::now();
            gputest::ok(gpu.device.wait(ticket));
            const auto done = Clock::now();
            if (run < 0)
                continue;
            best = std::min(best, ms(done - start));
            if (samples) {
                const auto& adapter = gpu.device.adapter();
                *samples << adapter.index << ',' << std::quoted(adapter.name, '"', '"') << ','
                         << (variant ? "distinct" : "shared") << ',' << run << ',' << stats.instances << ','
                         << stats.drawCalls << ',' << stats.uploadedInstances << ',' << ms(recorded - start) << ','
                         << ms(submitted - recorded) << ',' << ms(done - submitted) << ',' << ms(done - start) << ','
                         << value(gpu.device.gpuTime(ticket)) << '\n';
            }
        }
        std::cout << "  " << (variant ? "distinct params" : "shared params") << ": " << stats.drawCalls << " draw calls, "
                  << stats.instances << " instances, best " << best << " ms\n";
        gpu.complete(std::uint64_t(variant) + 1, s.resources);
    }
}

// GPU objects follow the cache: replaced meshes are released once no frame uses them.
void release(Gpu& gpu) {
    Scene s;
    s.place({0, 0, 0}, 1, s.flat({1, 0, 0, 1}, "red"));
    s.camera({0, 0, 8});
    gpu.fresh();
    auto first = s.frame(1);
    gpu.draw(*first);
    const auto live = gpu.objects.live();
    auto txn = s.resources.begin();
    auto bigger = pane();
    for (auto& p : bigger.positions)
        p = p * 2.f;
    ok(txn.replace(s.quad, bigger));
    ok(txn.commit());
    auto second = s.frame(2);
    gpu.draw(*second);
    CHECK(gpu.objects.live() == live + 1);
    gpu.complete(1, s.resources);
    CHECK(gpu.objects.live() == live);
    gpu.complete(2, s.resources);
    gpu.cache->shutdown();
    CHECK(gpu.objects.live() == 0);
}
}

int main(int argc, char** argv) try {
    bool requireValidation = argc > 1 && std::string(argv[1]) == "--require-validation";
    const bool benchmark = argc == 3 && std::string(argv[1]) == "--benchmark";
    CHECK(argc == 1 || (requireValidation && argc == 2) || benchmark);
    std::ofstream samples;
    if (benchmark) {
        samples.exceptions(std::ios::badbit | std::ios::failbit);
        samples.open(argv[2]);
        samples << "adapter,name,variant,frame,instances,draws,uploaded,record_ms,submit_ms,wait_ms,total_ms,gpu_ms\n"
                << std::setprecision(12);
    }
    auto created = Instance::create(testInstance(!benchmark));
    if (auto* error = std::get_if<Error>(&created)) {
        if (error->code == ErrorCode::GpuUnavailable && !requireValidation) {
            std::cout << "SKIP: " << error->message << "\n";
            return 77;
        }
        (void)value(std::move(created));
    }
    auto instance = std::get<std::unique_ptr<Instance>>(std::move(created));
    if (requireValidation)
        CHECK(instance->validating());
    auto compiler = value(ShaderCompiler::create());
    int tested = 0;
    for (auto& a : instance->adapters()) {
        if (!a.usable())
            continue;
        std::cout << "adapter " << a.index << ": " << a.name << "\n";
        DeviceOptions options;
        options.adapter = a.index;
        options.timing = benchmark;
        auto device = value(instance->createDevice(options));
        if (benchmark) {
            auto materials = value(rr::Materials::create(*compiler));
            Gpu gpu(*device, *materials);
            throughput(gpu, &samples);
            gputest::ok(device->waitIdle());
            ++tested;
            continue;
        }
        renderGraph(*device);
        auto materials = value(rr::Materials::create(*compiler));
        ok(materials->compile({"unlit", "float4 shade(Surface s) { return s.albedo; }", {}}));
        {
            Gpu gpu(*device, *materials);
            pickAgreement(gpu);
            animation(gpu);
            customMaterials(gpu);
            effects(gpu);
            canvas(gpu);
            viewports(gpu);
            blendedViewports(gpu);
            hiddenInterface(gpu);
            transparencyAndTextures(gpu);
            normalMapping(gpu);
            minification(gpu);
            mirrored(gpu);
            doubleSided(gpu);
            missingAttributesAndMask(gpu);
            residentScene(gpu);
            culling(gpu);
            shadows(gpu);
            clusteredLights(gpu);
            clusterOverflow(gpu);
            movingCanvasLight(gpu);
            batching2D(gpu);
            labels(gpu);
            rejections(gpu);
            throughput(gpu);
            release(gpu);
        }
        gputest::ok(device->waitIdle());
        ++tested;
    }
    if (benchmark)
        samples.close();
    CHECK(tested > 0);
    requireClean(*instance);
    std::cout << "renderer: " << tested << " adapter(s) passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << "\n";
    return 1;
}
