// R07: immutable frames, batching with per-instance picking, expiry of old hits, deferred device
// release across reloads and shutdown before the window closes.
#include <haniya/render/Device.hpp>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace haniya::render;
using haniya::world::Quat;
using haniya::world::Transform;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
template<class T> T value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
void ok(const Status& status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}

// A 1 x 1 window pane facing +Z, centered on the origin.
MeshData pane() {
    MeshData m;
    m.positions = {{-.5f, -.5f, 0}, {.5f, -.5f, 0}, {.5f, .5f, 0}, {-.5f, .5f, 0}};
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

struct FakeDevice : Device {
    std::uint64_t next = 1;
    std::set<std::uint64_t> alive;
    bool fail = false;
    Result<std::uint64_t> upload(const MeshData&) override {
        if (fail) return Error{ErrorCode::Exhausted, "device", "out of device memory"};
        alive.insert(next);
        return next++;
    }
    Result<std::uint64_t> upload(const TextureData&) override {
        alive.insert(next);
        return next++;
    }
    void destroy(std::uint64_t object) override {
        if (!alive.erase(object)) throw std::runtime_error("double destroy");
    }
};

struct Facade {
    World world;
    Resources resources;
    MeshHandle window;
    MaterialHandle glass, blue;
    std::vector<EntityHandle> windows;
    EntityHandle camera;

    Facade() {
        ok(install(world));
        auto txn = resources.begin();
        window = value(txn.mesh(pane(), "window"));
        glass = value(txn.material({}, "glass"));
        MaterialData tinted;
        tinted.baseColor = {0, 0, 1, 1};
        blue = value(txn.material(tinted, "blue"));
        ok(txn.commit());
        // A 10 x 10 grid of windows one unit apart on the z = 0 plane.
        for (int row = 0; row < 10; ++row)
            for (int column = 0; column < 10; ++column) windows.push_back(place(float(column) * 1.5f, float(row) * 1.5f, glass));
        camera = value(world.create());
        ok(world.setTransform(camera, Transform{{6.75f, 6.75f, 20}, {}, {1, 1, 1}}));
        ok(world.add(camera, Lens{}));
    }
    EntityHandle place(float x, float y, MaterialHandle material) {
        const auto e = value(world.create());
        ok(world.setTransform(e, Transform{{x, y, 0}, {}, {1, 1, 1}}));
        MeshInstance instance;
        instance.mesh = window;
        instance.materials[0] = material;
        ok(world.add(e, instance));
        return e;
    }
    // Normalized device position of a world point for the camera above (fov 60 degrees, square).
    std::pair<float, float> ndc(float x, float y) const {
        const float t = std::tan(1.0471976f / 2);
        return {(x - 6.75f) / 20 / t, (y - 6.75f) / 20 / t};
    }
};

void batching() {
    Facade f;
    ok(f.world.add(f.windows[37], Light{}));  // Lights do not draw.
    auto frame = value(extract(f.world, f.resources, 1));
    CHECK(frame->items.size() == 100 && frame->batches.size() == 1 && frame->views.size() == 1 && frame->lights.size() == 1);
    CHECK(frame->batches[0].begin == 0 && frame->batches[0].end == 100);
    // Window 37 sits at column 7, row 3.
    const auto [x, y] = f.ndc(7 * 1.5f, 3 * 1.5f);
    const auto hit = value(frame->pick(0, x, y, 1));
    CHECK(hit.entity == f.windows[37] && hit.meshName == "window" && hit.materialName == "glass" && hit.slot == 0);
    CHECK(std::abs(hit.distance - std::sqrt(3.75f * 3.75f + 2.25f * 2.25f + 400.f)) < 1e-3f && std::abs(hit.position.x - 10.5f) < 1e-3f);
    CHECK(frame->item(hit.pick)->entity == f.windows[37]);
    CHECK(!resolve(hit, f.world, f.resources));
    // A gap between windows hits nothing.
    const auto [gx, gy] = f.ndc(7 * 1.5f + .75f, 3 * 1.5f);
    CHECK(std::holds_alternative<Error>(frame->pick(0, gx, gy, 1)));
    // Changing one window's material splits it into its own batch; picking still finds it.
    MeshInstance blue;
    blue.mesh = f.window;
    blue.materials[0] = f.blue;
    ok(f.world.remove<MeshInstance>(f.windows[37]));
    ok(f.world.add(f.windows[37], blue));
    auto second = value(extract(f.world, f.resources, 2));
    CHECK(second->batches.size() == 2);
    const auto again = value(second->pick(0, x, y, 1));
    CHECK(again.entity == f.windows[37] && again.materialName == "blue");
    // The first frame still reports glass, and resolving its hit now expires.
    CHECK(value(frame->pick(0, x, y, 1)).materialName == "glass");
    const auto expired = resolve(hit, f.world, f.resources);
    CHECK(expired && expired->code == ErrorCode::Expired && expired->message.find("material slot") != std::string::npos);
    // Same world, same output.
    ExtractionStats stats{-1, -1, 999};
    auto third = value(extract(f.world, f.resources, 3, &stats));
    CHECK(stats.transformsMs >= 0 && stats.sortMs >= 0 && stats.rebuiltItems == third->items.size());
    CHECK(value(third->pick(0, x, y, 1)).pick == again.pick);
    CHECK(third->items.size() == second->items.size());
    for (std::size_t i = 0; i < third->items.size(); ++i) CHECK(third->items[i].entity == second->items[i].entity);
}

void replaced() {
    Facade f;
    auto frame = value(extract(f.world, f.resources, 1));
    const auto [x, y] = f.ndc(7 * 1.5f, 3 * 1.5f);
    const auto hit = value(frame->pick(0, x, y, 1));
    // Destroy the window and put a new one in its place; LIFO reuse gives it the same slot.
    ok(f.world.destroy(f.windows[37]));
    const auto replacement = f.place(7 * 1.5f, 3 * 1.5f, f.glass);
    CHECK(replacement.slot == f.windows[37].slot && replacement.generation != f.windows[37].generation);
    // The old frame still answers with the object it drew, and that answer is expired.
    CHECK(value(frame->pick(0, x, y, 1)).entity == f.windows[37]);
    const auto error = resolve(hit, f.world, f.resources);
    CHECK(error && error->code == ErrorCode::Expired && error->path == "frame.1" &&
          error->message.find("destroyed or replaced") != std::string::npos);
    auto next = value(extract(f.world, f.resources, 2));
    const auto fresh = value(next->pick(0, x, y, 1));
    CHECK(fresh.entity == replacement && !resolve(fresh, f.world, f.resources));
    // A stale instance is skipped with its reason instead of breaking extraction.
    ok(f.resources.release(f.blue));
    MeshInstance stale;
    stale.mesh = f.window;
    stale.materials[0] = f.blue;
    const auto broken = value(f.world.create());
    ok(f.world.setTransform(broken, Transform{}));
    ok(f.world.add(broken, stale));
    auto withSkip = value(extract(f.world, f.resources, 3));
    CHECK(withSkip->skipped.size() == 1 && withSkip->skipped[0].entity == broken && withSkip->items.size() == 100);
}

void layering() {
    Facade f;
    // A translucent pane in front of window 37 and an unpickable one further in front.
    MaterialData clear;
    clear.alpha = AlphaMode::Blend;
    clear.baseColor.a = .3f;
    auto txn = f.resources.begin();
    const auto haze = value(txn.material(clear, "haze"));
    ok(txn.commit());
    const auto front = f.place(7 * 1.5f, 3 * 1.5f, haze);
    ok(f.world.setTransform(front, Transform{{10.5f, 4.5f, 2}, {}, {1, 1, 1}}));
    const auto ghost = f.place(7 * 1.5f, 3 * 1.5f, f.glass);
    ok(f.world.setTransform(ghost, Transform{{10.5f, 4.5f, 4}, {}, {1, 1, 1}}));
    MeshInstance hidden = *std::as_const(f.world).find<MeshInstance>(ghost);
    hidden.pickable = false;
    ok(f.world.remove<MeshInstance>(ghost));
    ok(f.world.add(ghost, hidden));
    auto frame = value(extract(f.world, f.resources, 1));
    CHECK(frame->blendedBegin == 101 && frame->items.size() == 102);
    const auto [x, y] = f.ndc(7 * 1.5f, 3 * 1.5f);
    const auto all = frame->pickAll(0, x, y, 1);
    CHECK(all.size() == 2 && all[0].entity == front && all[1].entity == f.windows[37]);
    CHECK(value(frame->pick(0, x, y, 1)).entity == front);
    // Layers hide instances from a lens.
    MeshInstance masked = *std::as_const(f.world).find<MeshInstance>(front);
    masked.layers = 2;
    ok(f.world.remove<MeshInstance>(front));
    ok(f.world.add(front, masked));
    auto* lens = f.world.find<Lens>(f.camera);
    lens->layers = 1;
    auto layered = value(extract(f.world, f.resources, 2));
    CHECK(value(layered->pick(0, x, y, 1)).entity == f.windows[37]);
    // Rotated and scaled instances are picked in their own space.
    ok(f.world.setTransform(f.windows[0], Transform{{0, 0, 0}, Quat{0, 0, .3826834f, .9238795f}, {2, 2, 2}}));
    auto turned = value(extract(f.world, f.resources, 3));
    const auto [cx, cy] = f.ndc(.9f, 0);
    CHECK(value(turned->pick(0, cx, cy, 1)).entity == f.windows[0]);
    // Orthographic lens looking straight down -Z.
    lens->orthographic = true;
    lens->height = 30;
    auto flat = value(extract(f.world, f.resources, 4));
    const float ox = (3 * 1.5f - 6.75f) / 15, oy = (9 * 1.5f - 6.75f) / 15;
    CHECK(value(flat->pick(0, ox, oy, 1)).entity == f.windows[93]);
}

void devices() {
    Facade f;
    FakeDevice device;
    DeviceCache cache(device);
    auto first = value(extract(f.world, f.resources, 1));
    ok(cache.prepare(*first));
    CHECK(cache.stats().live == 1 && device.alive.size() == 1);
    CHECK(cache.stats().cacheHits == 0 && cache.stats().cacheMisses == 1 && cache.stats().duplicateMeshes == 99);
    Facade foreign;
    auto unrelated = value(extract(foreign.world, foreign.resources, 2));
    CHECK(cache.prepare(*unrelated)->code == ErrorCode::ForeignHandle);
    cache.complete(1, foreign.resources);
    CHECK(cache.stats().inFlight == 1);
    const auto v1 = first->items[0].meshVersion;
    const auto oldObject = cache.object(f.window, v1);
    // Reload the window mesh while frame 1 is still being drawn.
    auto bigger = pane();
    for (auto& p : bigger.positions) p = p * 1.2f;
    auto txn = f.resources.begin();
    ok(txn.replace(f.window, bigger));
    CHECK(f.resources.version(f.window) == v1);  // Not visible before commit.
    ok(txn.commit());
    const auto v2 = f.resources.version(f.window);
    CHECK(v2 != v1);
    auto second = value(extract(f.world, f.resources, 2));
    ok(cache.prepare(*second));
    CHECK(device.alive.size() == 2 && cache.object(f.window, v2) != oldObject);
    CHECK(cache.stats().cacheHits == 0 && cache.stats().cacheMisses == 2 && cache.stats().duplicateMeshes == 198);
    // Frame 1 still holds the old geometry and can finish.
    CHECK(first->items[0].data->positions[1].x == .5f && second->items[0].data->positions[1].x == .6f);
    cache.complete(2, f.resources);
    CHECK(device.alive.size() == 2 && device.alive.contains(oldObject));  // Frame 1 is unfinished.
    cache.complete(1, f.resources);
    CHECK(device.alive.size() == 1 && !device.alive.contains(oldObject) && cache.object(f.window, v1) == 0);
    // A failed upload leaves nothing new and does not mark the frame.
    auto other = f.resources.begin();
    const auto extra = value(other.mesh(pane(), "extra"));
    ok(other.commit());
    MeshInstance instance;
    instance.mesh = extra;
    instance.materials[0] = f.glass;
    ok(f.world.add(f.camera, instance));
    auto third = value(extract(f.world, f.resources, 3));
    device.fail = true;
    CHECK(cache.prepare(*third)->code == ErrorCode::Exhausted && cache.stats().inFlight == 0 && device.alive.size() == 1);
    CHECK(cache.stats().cacheMisses == 3);
    device.fail = false;
    ok(cache.prepare(*third));
    CHECK(cache.prepare(*third)->code == ErrorCode::Conflict);
    CHECK(cache.stats().cacheMisses == 4);
    // Releasing a mesh in use keeps its object until the frame finishes.
    ok(f.world.remove<MeshInstance>(f.camera));
    ok(f.resources.release(extra));
    CHECK(device.alive.size() == 2);
    cache.complete(3, f.resources);
    CHECK(device.alive.size() == 1);
    // Closing the window: everything goes, in flight or not.
    auto fourth = value(extract(f.world, f.resources, 4));
    ok(cache.prepare(*fourth));
    cache.shutdown();
    CHECK(device.alive.empty() && cache.stats().created == cache.stats().destroyed);
    CHECK(cache.prepare(*fourth)->code == ErrorCode::Locked);
}

void atlasUploads() {
    struct AtlasDevice : FakeDevice {
        std::map<std::uint64_t, std::vector<std::uint8_t>> images;
        std::size_t bytes = 0;
        bool supported = true;
        using FakeDevice::upload;
        Result<std::uint64_t> upload(const TextureData& data) override {
            const auto id = value(FakeDevice::upload(data));
            images[id] = data.pixels;
            bytes += data.pixels.size();
            return id;
        }
        Result<bool> updateTexture(std::uint64_t id, const TextureData& data, std::span<const TextureRegion> regions) override {
            if (!supported) return false;
            if (fail) return Error{ErrorCode::Exhausted, "atlas", "upload failed"};
            for (const auto& r : regions)
                for (auto y = r.y; y < r.y + r.height; ++y)
                    for (auto x = r.x; x < r.x + r.width; ++x) {
                        const auto i = y * data.width + x;
                        images.at(id).at(i) = data.pixels.at(i);
                        ++bytes;
                    }
            return true;
        }
        void destroy(std::uint64_t id) override {
            images.erase(id);
            FakeDevice::destroy(id);
        }
    } first, second, unsupported;
    Resources resources;
    TextureData data;
    data.width = 5;
    data.height = 4;
    data.format = PixelFormat::R8;
    data.srgb = false;
    data.pixels.resize(20);
    data.pixels[1] = 77;
    auto tx = resources.begin();
    const auto page = value(tx.texture(data));
    ok(tx.commit());
    const auto change = [&](TextureRegion region, std::vector<std::uint8_t> pixels) {
        auto more = resources.begin();
        auto error = more.updateTexture(page, region, std::as_bytes(std::span(pixels)));
        if (!error) error = more.commit();
        return error;
    };
    const auto frameOf = [&](std::uint64_t number) {
        Frame f;
        f.store = resources.id(), f.key.frame = number;
        f.textures.emplace_back(page, resources.share(page));
        f.textureVersions = {resources.version(page)}, f.textureDeltas = {resources.textureDeltas(page)};
        return f;
    };
    const auto a = frameOf(1);
    const auto v1 = a.textureVersions[0];
    DeviceCache cache(first), busy(second), fallback(unsupported);
    unsupported.supported = false;
    ok(cache.prepare(a));
    ok(busy.prepare(a));
    ok(fallback.prepare(a));
    cache.complete(1, resources);
    fallback.complete(1, resources);
    const auto original = cache.object(page, v1);
    ok(change({2, 1, 2, 1, 0}, {41, 0}));
    ok(change({2, 2, 2, 1, 0}, {0, 99}));  // A second version, before the first was drawn.
    CHECK(change({4, 1, 2, 1, 0}, {1, 2})->path == "texture.region" && change({0, 0, 2, 1, 0}, {1})->path == "texture.pixels");
    const auto b = frameOf(2);
    const auto v3 = b.textureVersions[0];
    auto wanted = data.pixels;
    wanted[7] = 41, wanted[13] = 99;
    CHECK(b.textures[0].second->pixels == wanted && a.textures[0].second->pixels == data.pixels && b.textureDeltas[0].size() == 2);

    first.fail = true;
    CHECK(cache.prepare(b)->code == ErrorCode::Exhausted);
    CHECK(cache.object(page, v1) == original && !cache.object(page, v3) && !cache.stats().inFlight);
    CHECK(first.images.at(original) == data.pixels);
    first.fail = false;
    ok(cache.prepare(b));
    CHECK(first.bytes == 24 && !cache.object(page, v1) && cache.object(page, v3) == original);
    CHECK(first.images.at(original) == wanted);
    ok(cache.prepare(a));  // replay an extracted, earlier version
    CHECK(cache.object(page, v1) != original && first.bytes == 44);
    CHECK(first.images.at(cache.object(page, v1)) == data.pixels);
    CHECK(first.images.at(original) == wanted);
    for (auto* other : {&busy, &fallback}) {
        ok(other->prepare(b));
        CHECK(other->object(page, v3) != other->object(page, v1) && other->object(page, v1));
    }
    CHECK(second.bytes == 40 && unsupported.bytes == 40);
    CHECK(second.images.at(busy.object(page, v1)) == data.pixels);
    CHECK(second.images.at(busy.object(page, v3)) == wanted);
}

void conflicts() {
    Facade f;
    auto a = f.resources.begin(), b = f.resources.begin();
    ok(a.replace(f.window, pane()));
    CHECK(b.replace(f.window, pane())->code == ErrorCode::Conflict);
    auto bad = pane();
    bad.indices[2] = 7;
    a.rollback();
    auto c = f.resources.begin();
    CHECK(c.replace(f.window, bad)->path == "mesh.indices[2]");
    const auto before = f.resources.stats().bytes;
    ok(c.replace(f.window, pane()));
    CHECK(f.resources.stats().bytes == before * 2 - sizeof(MaterialData) * 2);
    c.rollback();
    CHECK(f.resources.stats().bytes == before);
    // Releasing a mesh with a staged replacement, then reusing the slot, is not disturbed by the
    // late commit of that replacement.
    auto d = f.resources.begin();
    ok(d.replace(f.window, pane()));
    for (auto e : f.windows) ok(f.world.destroy(e));
    ok(f.resources.release(f.window));
    auto e = f.resources.begin();
    const auto reused = value(e.mesh(pane(), "reused"));
    ok(e.commit());
    ok(d.commit());
    CHECK(reused.slot == f.window.slot && f.resources.version(reused) != 0 && f.resources.name(reused) == "reused");
}

void misuse() {
    World world;
    Resources resources;
    ExtractionStats stats{1, 2, 3};
    CHECK(std::get<Error>(extract(world, resources, 1, &stats)).code == ErrorCode::MissingComponent);
    CHECK(stats.transformsMs == 0 && stats.sortMs == 0 && stats.rebuiltItems == 0);
    ok(install(world));
    auto empty = value(extract(world, resources, 1));
    CHECK(empty->items.empty() && empty->views.empty());
    CHECK(std::get<Error>(empty->pick(0, 0, 0, 1)).code == ErrorCode::OutOfRange);
    CHECK(!empty->item(1));
}
}

int main() {
    try {
        batching();
        replaced();
        layering();
        devices();
        atlasUploads();
        conflicts();
        misuse();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
