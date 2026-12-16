// R08 on a hidden OpenGL window: GPU pick ids agree with CPU picking, occlusion and transparency
// are explainable, moving an instance moves its pixels, custom shaders fall back on compile errors,
// instance parameters reach the shader, post effects switch on and off, the 2D canvas does not
// depend on 3D, and independent cameras draw into their own viewports.
#include "Graphics/FrameRenderer.hpp"
#include "raylib.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>

namespace r = haniya::render;
namespace gfx = haniya::gfx;
using Pose = haniya::world::Transform;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
constexpr int W = 160, H = 120;
constexpr float aspect = float(W) / H;

template<class T> T value(r::Result<T> result) {
    if (auto* error = std::get_if<r::Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
void ok(const r::Status& status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}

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
        if (color.a < 1) m.alpha = r::AlphaMode::Blend;
        return material(m, std::move(name));
    }
    r::EntityHandle place(r::Vec3 at, float scale, r::MaterialHandle mat, std::array<float, 4> params = {}, std::uint32_t layers = 1) {
        const auto e = value(world.create());
        ok(world.setTransform(e, Pose{at, {}, {scale, scale, scale}}));
        r::MeshInstance instance;
        instance.mesh = quad;
        instance.materials[0] = mat;
        instance.params = params;
        instance.layers = layers;
        ok(world.add(e, instance));
        return e;
    }
    r::EntityHandle camera(r::Vec3 at, r::Lens lens = {}) {
        const auto e = value(world.create());
        ok(world.setTransform(e, Pose{at, {}, {1, 1, 1}}));
        ok(world.add(e, lens));
        return e;
    }
    std::shared_ptr<const r::Frame> frame(std::uint64_t number) { return value(r::extract(world, resources, number)); }
};

struct Picture {
    Image image;
    explicit Picture(const RenderTexture& target) : image(LoadImageFromTexture(target.texture)) {
        if (!IsImageValid(image)) throw std::runtime_error("readback failed");
    }
    ~Picture() { UnloadImage(image); }
    Picture(const Picture&) = delete;
    ::Color at(int x, int y) const { return GetImageColor(image, x, H - 1 - y); }
    std::uint32_t id(int x, int y) const {
        const auto c = at(x, y);
        return gfx::Renderer::decode(c.r, c.g, c.b);
    }
    bool same(const Picture& other) const {
        return std::memcmp(image.data, other.image.data, std::size_t(W) * H * 4) == 0;
    }
};

bool is(::Color c, int red, int green, int blue, int tolerance = 2) {
    return std::abs(c.r - red) <= tolerance && std::abs(c.g - green) <= tolerance && std::abs(c.b - blue) <= tolerance;
}

std::uint32_t pickOf(const r::Frame& frame, r::EntityHandle e) {
    for (const auto& item : frame.items)
        if (item.entity == e) return item.pick;
    throw std::runtime_error("entity not drawn");
}

// Pixel of a world point at z for a perspective camera at c looking down -Z (fov 60 degrees).
std::pair<int, int> pixel(r::Vec3 c, float x, float y, float z = 0) {
    const float t = std::tan(1.0471976f / 2), d = c.z - z;
    const float nx = (x - c.x) / d / t / aspect, ny = (y - c.y) / d / t;
    return {int((nx + 1) * .5f * W), int((1 - ny) * .5f * H)};
}
std::pair<float, float> ndc(int x, int y) {
    return {(float(x) + .5f) / W * 2 - 1, 1 - (float(y) + .5f) / H * 2};
}

// One cache per Resources: cache keys are handles of that store. Each test starts a fresh one.
struct Gpu {
    gfx::RaylibDevice device;
    gfx::Shaders shaders;
    std::unique_ptr<r::DeviceCache> cache;
    std::unique_ptr<gfx::Renderer> renderer;
    std::set<std::uint64_t> flying;
    RenderTexture target = LoadRenderTexture(W, H);
    Gpu() {
        if (!IsRenderTextureValid(target)) throw std::runtime_error("render target unavailable");
        ok(shaders.compile(gfx::ShaderSource{"unlit", "vec4 shade(Surface s) { return s.albedo; }", {}}));
    }
    ~Gpu() {
        renderer.reset();
        cache.reset();
        UnloadRenderTexture(target);
    }
    void fresh() {
        renderer.reset();
        cache = std::make_unique<r::DeviceCache>(device);
        renderer = std::make_unique<gfx::Renderer>(device, *cache, shaders);
        flying.clear();
    }
    void prepare(const r::Frame& frame) {
        if (flying.insert(frame.key.frame).second) ok(cache->prepare(frame));
    }
    void complete(std::uint64_t frame, const r::Resources& resources) {
        for (auto f : flying)
            if (f <= frame) cache->complete(f, resources);
        std::erase_if(flying, [&](std::uint64_t f) { return f <= frame; });
    }
    gfx::Stats draw(const r::Frame& frame, const gfx::Options& options = {}) {
        prepare(frame);
        return value(renderer->draw(frame, target, options));
    }
    gfx::Stats ids(const r::Frame& frame, const gfx::Options& options = {}) {
        prepare(frame);
        return value(renderer->drawIds(frame, target, options));
    }
};

gfx::Options black() {
    gfx::Options o;
    o.clear = {0, 0, 0, 1};
    return o;
}

// Every interior pixel of the ID image names what the CPU picks there; edge pixels may differ
// by rasterization rules. Occlusion and non-pickable instances are reported the same way.
void pickAgreement(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto red = s.flat({1, 0, 0, 1}, "red", ""), blue = s.flat({0, 0, 1, 1}, "blue", "");
    std::vector<r::EntityHandle> grid;
    for (int row = 0; row < 5; ++row)
        for (int column = 0; column < 5; ++column) grid.push_back(s.place({column * 1.5f, row * 1.5f, 0}, 1, red));
    const auto front = s.place({3.4f, 3.4f, 1}, 1, red);  // Covers part of grid[12].
    const auto ghost = s.place({0, 0, 2}, 1.2f, blue);     // Visible but not pickable.
    s.world.find<r::MeshInstance>(ghost)->pickable = false;
    ok(s.world.add(value(s.world.create()), r::Light{}));
    const r::Vec3 eye{3, 3, 12};
    s.camera(eye);
    auto frame = s.frame(1);
    gpu.ids(*frame);
    Picture ids(gpu.target);
    int hits = 0, misses = 0, errors = 0;
    for (int y = 1; y < H - 1; y += 2)
        for (int x = 1; x < W - 1; x += 2) {
            const auto id = ids.id(x, y);
            if (ids.id(x - 1, y) != id || ids.id(x + 1, y) != id || ids.id(x, y - 1) != id || ids.id(x, y + 1) != id) continue;
            const auto [nx, ny] = ndc(x, y);
            const auto cpu = frame->pick(0, nx, ny, aspect);
            const auto expected = std::holds_alternative<r::Hit>(cpu) ? std::get<r::Hit>(cpu).pick : 0u;
            if (expected != id) ++errors;
            (id ? hits : misses)++;
        }
    if (errors) throw std::runtime_error("GPU and CPU picking disagree on " + std::to_string(errors) + " pixels");
    CHECK(hits > 150 && misses > 400);
    // The front pane hides grid[12] where they overlap; both are under the pixel.
    const auto [ox, oy] = pixel(eye, 3.2f, 3.2f, 1);
    CHECK(ids.id(ox, oy) == pickOf(*frame, front));
    const auto [nx, ny] = ndc(ox, oy);
    const auto all = frame->pickAll(0, nx, ny, aspect);
    CHECK(all.size() == 2 && all[0].entity == front && all[1].entity == grid[12]);
    // The ghost is drawn in color but picking sees through it to grid[0].
    const auto [gx, gy] = pixel(eye, .2f, .2f, 2);
    CHECK(ids.id(gx, gy) == pickOf(*frame, grid[0]));
    gpu.draw(*frame, black());
    Picture color(gpu.target);
    const auto ghostColor = color.at(gx, gy);
    CHECK(ghostColor.b > 100 && ghostColor.r < 10);
    gpu.complete(1, s.resources);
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
    gpu.ids(*second);
    {
        Picture ids(gpu.target);
        CHECK(ids.id(ax, ay) == 0 && ids.id(bx, by) == pickOf(*second, e));
    }
    gpu.draw(*first, black());
    Picture old(gpu.target);
    CHECK(is(old.at(ax, ay), 255, 0, 0) && is(old.at(bx, by), 0, 0, 0));
    gpu.complete(2, s.resources);
}

// Compile errors name the user's line and keep the last good program; unknown names fall back to
// the standard shader and are reported. Material and instance params reach the shader.
void shaders(Gpu& gpu) {
    gpu.fresh();
    auto& sh = gpu.shaders;
    const auto before = sh.compilations();
    const auto broken = sh.compile(gfx::ShaderSource{"unlit", "vec4 shade(Surface s) {\n    return s.albedo * missing;\n}", {}});
    CHECK(broken && broken->path == "shader.unlit" && broken->message.find("line 2") != std::string::npos);
    CHECK(sh.compilations() == before + 1 && sh.has("unlit"));
    const auto params = sh.compile(gfx::ShaderSource{"bad", "vec4 shade(Surface s) { return s.albedo; }", {"a", "b", "c", "d", "e"}});
    CHECK(params && params->code == r::ErrorCode::OutOfRange);
    const auto name = sh.compile(gfx::ShaderSource{"bad", "vec4 shade(Surface s) { return s.albedo; }", {"not-a-name"}});
    CHECK(name && name->code == r::ErrorCode::InvalidValue && !sh.has("bad"));
    ok(sh.compile(gfx::ShaderSource{"mix", "vec4 shade(Surface s) { return vec4(strength, s.instance.y, s.instance.z, 1.0); }", {"strength"}}));

    Scene s;
    r::MaterialData mix;
    mix.shader = "mix";
    mix.params = {1, 0, 0, 0};
    const auto m = s.material(mix, "mix");
    const auto yellow = s.place({-2, 0, 0}, 1, m, {0, 1, 0, 0});
    const auto magenta = s.place({0, 0, 0}, 1, m, {0, 0, 1, 0});
    s.place({2, 0, 0}, 1, m, {0, 1, 0, 0});
    const auto red = s.place({0, 2, 0}, 1, s.flat({1, 0, 0, 1}, "red"));  // Still the last good unlit.
    const auto ghost = s.place({0, -2, 0}, 1, s.flat({.3f, .3f, .3f, 1}, "ghost", "ghost"));
    ok(s.world.add(value(s.world.create()), r::Light{}));
    const r::Vec3 eye{0, 0, 8};
    s.camera(eye);
    auto frame = s.frame(1);
    const auto stats = gpu.draw(*frame, black());
    CHECK(stats.instances == 5 && stats.drawCalls == 3 && stats.fallbacks == std::vector<std::string>{"shader.ghost"});
    Picture p(gpu.target);
    auto at = [&](float x, float y) { const auto [px, py] = pixel(eye, x, y); return p.at(px, py); };
    CHECK(is(at(-2, 0), 255, 255, 0) && is(at(0, 0), 255, 0, 255) && is(at(2, 0), 255, 255, 0));
    CHECK(is(at(0, 2), 255, 0, 0));
    const auto lit = at(0, -2);  // Standard lighting: grey, neither black nor full white.
    CHECK(lit.r > 40 && lit.r < 250 && lit.r == lit.g);
    (void)yellow, (void)magenta, (void)red, (void)ghost;
    gpu.complete(1, s.resources);
}

// Effects apply to the 3D image only, in order, and never to pick ids. A broken effect keeps the
// last good one; a missing one is left out and reported.
void effects(Gpu& gpu) {
    gpu.fresh();
    auto& sh = gpu.shaders;
    ok(sh.compile(gfx::EffectSource{"invert", "vec4 effect(vec2 uv) {\n    vec4 c = texture(source, uv);\n    return vec4(1.0 - c.rgb, 1.0);\n}"}));
    const auto broken = sh.compile(gfx::EffectSource{"invert", "vec4 effect(vec2 uv) {\n    return nope;\n}"});
    CHECK(broken && broken->path == "shader.invert" && broken->message.find("line 2") != std::string::npos);
    Scene s;
    // Upper-left placement shows the image is not flipped by the effect pass.
    const auto e = s.place({-2, 1.5f, 0}, 1, s.flat({1, 0, 0, 1}, "red"));
    const r::Vec3 eye{0, 0, 8};
    s.camera(eye);
    auto frame = s.frame(1);
    const auto [x, y] = pixel(eye, -2, 1.5f);
    auto options = black();
    gpu.draw(*frame, options);
    Picture plain(gpu.target);
    CHECK(is(plain.at(x, y), 255, 0, 0) && is(plain.at(W - x, H - y), 0, 0, 0));
    options.effects = {"invert"};
    gpu.draw(*frame, options);
    {
        Picture inverted(gpu.target);
        CHECK(is(inverted.at(x, y), 0, 255, 255) && is(inverted.at(W - x, H - y), 255, 255, 255));
    }
    options.effects = {"invert", "invert"};
    gpu.draw(*frame, options);
    {
        Picture twice(gpu.target);
        CHECK(twice.same(plain));
    }
    options.effects = {"blur"};
    const auto stats = gpu.draw(*frame, options);
    CHECK(stats.fallbacks == std::vector<std::string>{"effect.blur"});
    {
        Picture missing(gpu.target);
        CHECK(missing.same(plain));
    }
    options.effects = {"invert"};
    gpu.ids(*frame, options);
    Picture ids(gpu.target);
    CHECK(ids.id(x, y) == pickOf(*frame, e) && ids.id(W - x, H - y) == 0);
    gpu.complete(1, s.resources);
}

// Grouping adjacent canvas items must preserve the top colour and pick ID.
void orderedCanvasBatch(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto m = s.flat({1, 1, 1, 1}, "batch");
    const auto a = s.place({0, 0, 0}, 4, m);
    const auto b = s.place({0, 0, 0}, 2, m);
    s.world.find<r::MeshInstance>(a)->tint = {1, 0, 0, 1};
    s.world.find<r::MeshInstance>(b)->tint = {0, 1, 0, 1};
    ok(s.world.add(b, r::Canvas{2, 0}));
    ok(s.world.add(a, r::Canvas{1, 0}));
    s.camera({0, 0, 10});
    auto frame = s.frame(1);
    CHECK(gpu.draw(*frame, black()).drawCalls == 1);
    CHECK(is(Picture(gpu.target).at(W / 2, H / 2), 0, 255, 0));
    CHECK(gpu.ids(*frame).drawCalls == 1);
    CHECK(Picture(gpu.target).id(W / 2, H / 2) == pickOf(*frame, b));
    gpu.complete(1, s.resources);
}

// The canvas draws after 3D and effects without depth, ordered by layer then order.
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
        return std::pair{int((x / (6 * aspect) + 1) * .5f * W), int((1 - y / 6) * .5f * H)};
    };
    auto options = black();
    auto flat = s.frame(1);
    CHECK(flat->canvasBegin == 0 && flat->items.size() == 2);
    gpu.draw(*flat, options);
    Picture with3D(gpu.target);
    options.threeD = false;
    gpu.draw(*flat, options);
    {
        Picture without3D(gpu.target);
        CHECK(without3D.same(with3D));
    }
    const auto [ox, oy] = at(1, 1);    // Both overlap: the higher layer wins.
    const auto [rx, ry] = at(-1, -1);  // Only a.
    CHECK(is(with3D.at(ox, oy), 0, 255, 0) && is(with3D.at(rx, ry), 255, 0, 0));
    gpu.ids(*flat);
    {
        Picture ids(gpu.target);
        const auto [nx, ny] = ndc(ox, oy);
        CHECK(ids.id(ox, oy) == pickOf(*flat, b) && value(flat->pick(0, nx, ny, aspect)).entity == b);
        CHECK(ids.id(rx, ry) == pickOf(*flat, a));
    }
    // A 3D pane in front of the canvas in depth still draws under it.
    const auto d = s.place({-1, -1, 5}, 6, s.flat({0, 0, 1, 1}, "blue"));
    auto mixed = s.frame(2);
    options.threeD = true;
    gpu.draw(*mixed, options);
    const auto [dx, dy] = at(-3.5f, -3.5f);  // Only d.
    {
        Picture both(gpu.target);
        CHECK(is(both.at(rx, ry), 255, 0, 0) && is(both.at(ox, oy), 0, 255, 0) && is(both.at(dx, dy), 0, 0, 255));
    }
    options.threeD = false;
    gpu.draw(*mixed, options);
    {
        Picture flatOnly(gpu.target);
        CHECK(is(flatOnly.at(dx, dy), 0, 0, 0) && is(flatOnly.at(ox, oy), 0, 255, 0) && is(flatOnly.at(rx, ry), 255, 0, 0));
    }
    options.threeD = true;
    options.canvas = false;
    gpu.draw(*mixed, options);
    {
        Picture noCanvas(gpu.target);
        const auto [bx, by] = at(3, 3);  // Only b, which is canvas.
        CHECK(is(noCanvas.at(rx, ry), 0, 0, 255) && is(noCanvas.at(ox, oy), 0, 0, 255) && is(noCanvas.at(bx, by), 0, 0, 0));
    }
    (void)d;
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
        Picture p(gpu.target);
        CHECK(is(p.at(W / 4, H / 2), 255, 0, 0) && is(p.at(3 * W / 4, H / 2), 0, 255, 0));
        CHECK(is(p.at(2, H / 2), 0, 0, 0) && is(p.at(W - 3, H / 2), 0, 0, 0));
    }
    gpu.ids(*frame);
    Picture ids(gpu.target);
    CHECK(ids.id(W / 4, H / 2) == pickOf(*frame, left) && ids.id(3 * W / 4, H / 2) == pickOf(*frame, right));
    const float half = aspect / 2;
    CHECK(value(frame->pick(1, 0, 0, half)).entity == left && value(frame->pick(0, 0, 0, half)).entity == right);
    gpu.complete(1, s.resources);
}

// Blended surfaces draw after opaque ones without writing depth, so they mix with what is behind
// and vanish behind nearer opaque surfaces. Textures use glTF orientation and are decoded from sRGB.
void transparencyAndTextures(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto back = s.place({0, 0, 0}, 3, s.flat({1, 0, 0, 1}, "red"));
    const auto glass = s.place({0, 0, 1}, 1, s.flat({0, 0, 1, .5f}, "glass"));
    s.place({1, 0, -1}, 1, s.flat({0, 1, 0, .5f}, "hidden"));  // Behind the red pane.
    r::TextureData t;
    t.width = t.height = 2;
    t.filter = r::Filter::Nearest;
    // The opaque board must replace RGB even where the texture stores fractional alpha.
    t.pixels = {255, 0, 0, 128, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    auto txn = s.resources.begin();
    const auto texture = value(txn.texture(t, "checker"));
    ok(txn.commit());
    r::MaterialData m;
    m.shader = "unlit";
    m.baseTexture = texture;
    const auto board = s.place({-4, 0, 0}, 2, s.material(m, "board"));
    const r::Vec3 eye{0, 0, 10};
    s.camera(eye);
    auto frame = s.frame(1);
    CHECK(frame->textures.size() == 1);
    gpu.draw(*frame, black());
    Picture p(gpu.target);
    const auto [gx, gy] = pixel(eye, 0, 0, 1);
    const auto mixed = p.at(gx, gy);
    CHECK(mixed.a == 255);
    CHECK(mixed.r > 100 && mixed.r < 160 && mixed.b > 100 && mixed.b < 160 && mixed.g < 5);
    const auto [hx, hy] = pixel(eye, 1, 0, -1);
    CHECK(is(p.at(hx, hy), 255, 0, 0));
    auto quadrant = [&](float x, float y) { const auto [px, py] = pixel(eye, x, y); return p.at(px, py); };
    CHECK(is(quadrant(-4.5f, .5f), 255, 0, 0) && is(quadrant(-3.5f, .5f), 0, 255, 0));
    CHECK(is(quadrant(-4.5f, -.5f), 0, 0, 255) && is(quadrant(-3.5f, -.5f), 255, 255, 255));
    gpu.ids(*frame);
    Picture ids(gpu.target);
    CHECK(ids.id(gx, gy) == pickOf(*frame, glass) && value(frame->pick(0, ndc(gx, gy).first, ndc(gx, gy).second, aspect)).entity == glass);
    (void)back, (void)board;
    gpu.complete(1, s.resources);
}

// Not asserted: frame cost for 10 000 instances that share or differ in params, for D-002.
void throughput(Gpu& gpu) {
    gpu.fresh();
    Scene s;
    const auto m = s.flat({1, 0, 0, 1}, "red", "");
    std::vector<r::EntityHandle> all;
    for (int i = 0; i < 10000; ++i) all.push_back(s.place({float(i % 100) - 50, float(i / 100) - 50, 0}, .8f, m));
    ok(s.world.add(value(s.world.create()), r::Light{}));
    s.camera({0, 0, 90});
    for (int variant = 0; variant < 2; ++variant) {
        if (variant)
            for (std::size_t i = 0; i < all.size(); ++i) s.world.find<r::MeshInstance>(all[i])->params = {float(i), 0, 0, 0};
        auto frame = s.frame(std::uint64_t(variant) + 1);
        gfx::Stats stats;
        double best = 1e9;
        for (int run = 0; run < 5; ++run) {
            const double start = GetTime();
            stats = gpu.draw(*frame);
            Picture sync(gpu.target);  // Readback waits for the GPU.
            best = std::min(best, (GetTime() - start) * 1000);
        }
        std::cout << (variant ? "distinct params" : "shared params") << ": " << stats.drawCalls << " draw calls, "
                  << stats.instances << " instances, best " << best << " ms\n";
        gpu.complete(std::uint64_t(variant) + 1, s.resources);
    }
}

// GPU objects follow the cache: replaced meshes are released once no frame uses them.
void release(Gpu& gpu) {
    Scene s;
    const auto e = s.place({0, 0, 0}, 1, s.flat({1, 0, 0, 1}, "red"));
    s.camera({0, 0, 8});
    gpu.fresh();
    auto first = s.frame(1);
    gpu.draw(*first);
    const auto live = gpu.device.live();
    // Replace the mesh while frame 1 is still in flight: both versions stay on the device.
    auto txn = s.resources.begin();
    auto bigger = pane();
    for (auto& p : bigger.positions) p = p * 2.f;
    ok(txn.replace(s.quad, bigger));
    ok(txn.commit());
    auto second = s.frame(2);
    gpu.draw(*second);
    CHECK(gpu.device.live() == live + 1);
    gpu.complete(1, s.resources);
    CHECK(gpu.device.live() == live);
    gpu.complete(2, s.resources);
    gpu.cache->shutdown();
    CHECK(gpu.device.live() == 0);
    (void)e;
}
}

int main() try {
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(64, 64, "FrameRenderTests");
    if (!IsWindowReady()) throw std::runtime_error("no OpenGL window");
    {
        Gpu gpu;
        pickAgreement(gpu);
        animation(gpu);
        shaders(gpu);
        effects(gpu);
        orderedCanvasBatch(gpu);
        canvas(gpu);
        viewports(gpu);
        transparencyAndTextures(gpu);
        throughput(gpu);
        release(gpu);
    }
    CloseWindow();
    std::cout << "frame render tests passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
