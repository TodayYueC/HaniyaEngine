// What is made away from the thread that draws: pipelines, whose absence never changes a finished picture, and
// textures and meshes that are on the graphics card before a frame asks for them.
#include "SmoothingTestSupport.hpp"

#include <atomic>
#include <chrono>
#include <thread>

using namespace smoothingtest;

namespace {
r::TextureData checks(std::uint32_t size, bool volume = false) {
    r::TextureData t;
    t.width = t.height = size;
    if (volume) t.layers = size, t.dimension = r::TextureDimension::Tex3D;
    t.pixels.resize(std::size_t{size} * size * t.layers * 4);
    for (std::size_t i = 0; i < t.pixels.size(); ++i) t.pixels[i] = i % 4 == 3 ? 255 : std::uint8_t(i / 4 * 37 + i / (size * 4) * 11 + i % 4 * 50);
    return t;
}

void testFill(Device& dev) {
    // More than one piece of 16 MiB, on another thread while this one uploads and draws nothing wrong.
    constexpr std::uint32_t n = 2600;
    std::vector<std::uint8_t> pixels(std::size_t{n} * n * 4), small(std::size_t{n / 2} * (n / 2) * 4, 77);
    for (std::size_t i = 0; i < pixels.size(); ++i) pixels[i] = std::uint8_t(i * 2654435761u >> 24);
    const auto texture = value(dev.createTexture({n, n, Format::RGBA8Unorm, Sampled | CopySource | CopyDestination, "filled", 2}));
    const auto buffer = value(dev.createBuffer({pixels.size(), Storage | TransferSource, Memory::Device, "filled"}));
    std::optional<Error> failed;
    std::atomic<bool> over = false;
    std::thread other([&] {
        const TexturePixels levels[] = {{std::as_bytes(std::span(pixels)), 0, 0}, {std::as_bytes(std::span(small)), 1, 0}};
        failed = dev.fill(texture, levels);
        if (!failed) failed = dev.fill(buffer, std::as_bytes(std::span(pixels)));
        over = true;
    });
    int rounds = 0;
    while (!over || rounds < 3) {
        const std::vector<std::uint8_t> mine(4 << 20, std::uint8_t(rounds++));
        const auto b = value(dev.createBuffer({mine.size(), Storage | TransferSource, Memory::Device, "ring"}, std::as_bytes(std::span(mine))));
        const auto back = value(dev.createBuffer({mine.size(), TransferDestination, Memory::Readback, "back"}));
        auto list = dev.commands();
        list.copyBuffer(b, 0, back, 0, mine.size());
        ok(dev.wait(ok(dev.submit(std::move(list)))));
        const auto got = value(dev.read(back));
        CHECK(std::memcmp(got.data(), mine.data(), mine.size()) == 0);
        dev.destroy(b), dev.destroy(back);
    }
    other.join();
    ok(failed);
    CHECK(value(dev.read(texture)) == pixels);
    const auto back = value(dev.createBuffer({pixels.size(), TransferDestination, Memory::Readback, "back"}));
    const auto level = value(dev.createBuffer({small.size(), TransferDestination, Memory::Readback, "back"}));
    auto list = dev.commands();
    list.copyBuffer(buffer, 0, back, 0, pixels.size());
    list.copyTextureToBuffer(texture, level, {.mip = 1, .width = n / 2, .height = n / 2});
    ok(dev.wait(ok(dev.submit(std::move(list)))));
    CHECK(std::memcmp(value(dev.read(back)).data(), pixels.data(), pixels.size()) == 0);
    CHECK(std::memcmp(value(dev.read(level)).data(), small.data(), small.size()) == 0);

    const TexturePixels again[] = {{std::as_bytes(std::span(pixels)), 0, 0}};
    CHECK(codeOf(dev.fill(texture, again)) == ErrorCode::InvalidValue);  // It has its contents.
    const auto fresh = value(dev.createTexture({8, 8, Format::RGBA8Unorm, Sampled | CopyDestination, "fresh"}));
    const TexturePixels wrong[] = {{std::as_bytes(std::span(pixels)).first(100), 0, 0}}, missing[] = {{std::as_bytes(std::span(pixels)).first(256), 1, 0}};
    CHECK(codeOf(dev.fill(fresh, wrong)) == ErrorCode::OutOfRange && codeOf(dev.fill(fresh, missing)) == ErrorCode::OutOfRange);
    CHECK(codeOf(dev.fill(buffer, std::vector<std::byte>(pixels.size() + 1))) == ErrorCode::InvalidValue);
    dev.destroy(texture), dev.destroy(fresh), dev.destroy(buffer), dev.destroy(back), dev.destroy(level);
    CHECK(codeOf(dev.fill(texture, again)) == ErrorCode::StaleHandle);
    // A list that failed takes what was released to it along.
    const auto before = dev.stats().buffers;
    {
        auto broken = dev.commands();
        broken.setPipeline({});
        broken.release(value(dev.createBuffer({64, Storage, Memory::Device, "released"})));
    }
    ok(dev.waitIdle());
    CHECK(dev.stats().buffers == before);
}

void testLoad(Device& dev, rr::Materials& materials) {
    Scene direct(dev, materials), early(dev, materials);
    const auto build = [&](Scene& s, bool ahead) {
        // Shared with the resources, as assets are.
        const auto textures = {checks(256), checks(16, true)};
        std::vector<r::CheckedTexture> checked;
        for (auto t : textures) checked.push_back(value(r::checked(std::make_shared<const r::TextureData>(std::move(t)))));
        auto mesh = value(r::checked(std::make_shared<const r::MeshData>(makeQuad(.8f, .8f))));
        if (ahead) {
            std::vector<std::shared_ptr<rr::GpuDevice::Loaded>> loaded(3);
            std::thread([&] {
                for (int i = 0; i < 2; ++i) loaded[i] = value(s.objects.load(*checked[i].data));
                loaded[2] = value(s.objects.load(*mesh.data));
            }).join();
            const std::shared_ptr<const void> sources[] = {checked[0].data, checked[1].data, mesh.data};
            for (int i = 0; i < 3; ++i) s.cache.hold(sources[i], value(s.objects.take(*loaded[i])));
            // A second one of the same is not kept.
            s.cache.hold(sources[2], value(s.objects.take(*value(s.objects.load(*mesh.data)))));
            CHECK(s.objects.live() == 3);
        }
        auto tx = s.res.begin();
        const auto flat = value(tx.texture(checked[0], "flat"));
        (void)value(tx.texture(checked[1], "volume"));
        const auto shape = value(tx.mesh(mesh, "shape"));
        r::MaterialData m;
        m.unlit = true;
        m.baseTexture = flat;
        const auto material = value(tx.material(m, "checked"));
        ok(tx.commit());
        const auto e = value(s.world.create());
        ok(s.world.setTransform(e, {{0, 0, 2}, {}, {2, 2, 1}}));
        ok(s.world.add(e, makeInst(shape, material)));
        return std::array{e, r::EntityHandle{}};
    };
    build(direct, false);
    build(early, true);
    const auto uploads = early.cache.stats().created;
    CHECK(early.draw({}) == direct.draw({}));
    CHECK(early.cache.stats().created == uploads);  // Nothing was left to upload.
    // What is held goes when its content does.
    {
        const auto content = std::make_shared<const r::TextureData>(checks(32));
        early.cache.hold(content, value(early.objects.take(*value(early.objects.load(*content)))));
        const auto live = early.objects.live();
        (void)early.draw({});
        CHECK(early.objects.live() == live);
    }
    const auto live = early.objects.live();
    (void)early.draw({});
    CHECK(early.objects.live() == live - 1);
    r::TextureData bad = checks(8);
    bad.pixels.pop_back();
    CHECK(std::holds_alternative<Error>(early.objects.load(bad)));
}

rr::ShaderSource tinted(const char* name, const char* colour) {
    rr::ShaderSource s;
    s.name = name;
    s.mode = rr::ShaderMode::Hooks;
    s.hooks = rr::ShaderHook::Surface;
    // Another program in every run, which no cache of a driver knows yet: its pipelines are ready one after the other.
    static const auto run = std::to_string(100 + std::chrono::steady_clock::now().time_since_epoch().count() % 1000000);
    s.code = std::string("void surface(inout Surface s, SurfaceContext ctx) { s.albedo = float4(") + colour + ", 1) * (s.uv.x > " + run + " ? 0.5 : 1.0); }\n";
    return s;
}

void testReady(Device& dev, rr::Materials& materials) {
    ok(materials.compile(tinted("background_red", "1, 0, 0")));
    ok(materials.compile(tinted("background_blue", "0, 0, 1")));
    rr::ShaderSource fog;
    fog.name = "background_fog";
    fog.mode = rr::ShaderMode::Hooks;
    fog.hooks = rr::ShaderHook::Fog;
    fog.code = "float3 fog(float3 color, float depth, float3 worldPos, EnvContext env) { return lerp(color, float3(0.2, 0.2, 0.2), 0.5); }\n";
    ok(materials.compile(fog));

    Scene s(dev, materials), patient(dev, materials);
    const auto light = [](Scene& scene) {
        const auto sun = value(scene.world.create());
        ok(scene.world.setTransform(sun, {{}, {-std::sin(.4f), 0, 0, std::cos(.4f)}, {1, 1, 1}}));
        r::Light l;
        l.castShadows = true;
        ok(scene.world.add(sun, l));
    };
    r::MaterialData grey, red;
    red.shader = "background_red";
    for (auto* each : {&s, &patient}) {
        light(*each);
        each->item(each->material(grey, "grey"), {{0, 0, -1}, {}, {6, 6, 1}});
    }
    const auto ready = [&](const rr::Options& o) {
        const auto f = s.frame();
        ok(s.cache.prepare(*f));
        auto options = o;
        options.resources = &s.res;
        const bool is = s.renderer.ready(*f, Format::RGBA8Unorm, options);
        s.cache.complete(f->key.frame, s.res);
        return is;
    };
    auto look = with(4, true, true);
    look.leaveUnready = true;
    CHECK(!ready(look));
    s.renderer.finish();
    CHECK(ready(look) && ready(look));
    look.atmosphere->exposure = 1.5f;  // Another number is no other look.
    look.atmosphere->fog.density = .1f;
    CHECK(ready(look));
    look = with(4, true, true);
    look.leaveUnready = true;
    auto waits = look;
    waits.leaveUnready = false;
    rr::Stats stats;
    // The rehearsal has left no trace in what accumulates.
    for (int i = 0; i < 4; ++i) {
        CHECK(s.draw(look, 1, {}, &stats) == patient.draw(waits));
        CHECK(stats.leftOut == 0);
        if (i == 1) {
            auto other = look;
            other.shadows = false;
            (void)ready(other);
        }
    }

    // A thing whose material was never drawn is left out until its pipelines are there, and all others are drawn.
    const auto place = haniya::world::Transform{{0, 0, 1}, {}, {1, 1, 1}};
    const auto mover = s.item(s.material(red, "red"), place);
    (void)s.draw(look, 1, {}, &stats);
    CHECK(stats.leftOut > 0);
    Image shown;
    for (int i = 0; i < 2000 && stats.leftOut; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        shown = s.draw(look, 1, {}, &stats);
    }
    // Its first picture shows nothing of what the average of the frames before had there.
    patient.item(patient.material(red, "red"), place);
    const auto want = pixel(patient.draw(waits), W, W / 2, H / 2);
    CHECK(stats.leftOut == 0 && want[0] > 2 * want[1] && near(pixel(shown, W, W / 2, H / 2), want));
    // What was drawn before never disappears: with other settings the frame waits.
    auto plain = with(1, false, false);
    plain.leaveUnready = true;
    (void)s.draw(plain, 1, {}, &stats);
    CHECK(stats.leftOut == 0);
    ok(s.world.destroy(mover));

    // Materials that are announced are there when they are first drawn, in every pass.
    auto foggy = look;
    foggy.fogShader = "background_fog";
    (void)s.draw(foggy, 1, {}, &stats);
    if (!ready(foggy)) s.renderer.finish();
    CHECK(ready(foggy));
    r::MaterialData blue, glass;
    blue.shader = "background_blue";
    glass.alpha = r::AlphaMode::Blend;
    glass.baseColor = {1, 1, 0, .5f};
    glass.clearcoat = 1;
    const r::MaterialData* announced[] = {&blue, &glass};
    const auto there = s.renderer.expect(announced);
    for (int i = 0; i < 4000 && !there(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(there());
    s.item(s.material(glass, "glass"), {{1, 0, 1}, {}, {1, 1, 1}});
    (void)s.draw(foggy, 1, {}, &stats);
    CHECK(stats.leftOut == 0);
    s.item(s.material(blue, "blue"), place);  // Its shader was never compiled together with the fog, which takes a build to know.
    for (int i = 0; i < 2000; ++i) {
        shown = s.draw(foggy, 1, {}, &stats);
        if (!stats.leftOut) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(stats.leftOut == 0 && pixel(shown, W, W / 2, H / 2)[2] > pixel(shown, W, W / 2, H / 2)[0]);

    // A frame that cannot be drawn is no reason to wait; drawing it says what is wrong.
    auto broken = look;
    broken.pipeline.passes.push_back({});
    broken.pipeline.passes[0].name = "nothing";
    broken.pipeline.passes[0].shader = "no such shader";
    if (!ready(broken)) s.renderer.finish();
    CHECK(ready(broken));
}

void testStandsIn(Device& dev, rr::Materials& materials) {
    Scene s(dev, materials);
    auto tx = s.res.begin();
    const auto cube = value(tx.texture(checks(8), "sky")), kept = value(tx.texture(checks(8), "kept"));
    ok(tx.commit());
    rr::Options shown = blendedLinearly(), wanted = shown;
    shown.resources = wanted.resources = &s.res;
    shown.pipeline.passes.resize(1);
    shown.pipeline.passes[0].name = "ink";
    CHECK(rr::Renderer::standsIn(shown, wanted));  // A pass that only draws into the picture may go on or start late.
    shown.pipeline.passes[0].textures["paper"].texture = cube;
    CHECK(rr::Renderer::standsIn(shown, wanted));
    auto writes = shown;
    writes.pipeline.passes[0].storageTextures["out"].texture = kept;
    CHECK(!rr::Renderer::standsIn(writes, wanted) && !rr::Renderer::standsIn(wanted, writes) && rr::Renderer::standsIn(writes, writes));
    auto reads = wanted;
    reads.reads.push_back({"sceneColor"});
    CHECK(!rr::Renderer::standsIn(shown, reads));
    auto away = s.res.begin();
    ok(away.release(cube));
    ok(away.commit());
    s.res.sweep([](auto&) {});
    CHECK(!rr::Renderer::standsIn(shown, wanted) && rr::Renderer::standsIn(wanted, shown));
}
}  // namespace

int main(int argc, char** argv) {
    return run(argc, argv, "BackgroundTests", [](Device& device, rr::Materials& materials) {
        testFill(device);
        testLoad(device, materials);
        testReady(device, materials);
        testStandsIn(device, materials);
    });
}
