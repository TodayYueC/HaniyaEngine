// G04-P1: exercise a persistent extractor against full extraction, without a device.
#include <haniya/render/Frame.hpp>
#include <cmath>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace haniya::render;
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

void compare(const Frame& actual, const Frame& reference) {
    CHECK(actual.key == reference.key);
    CHECK(actual.meshes == reference.meshes && actual.textures == reference.textures);
    CHECK(actual.materialNames == reference.materialNames && actual.materials.size() == reference.materials.size());
    for (std::size_t i = 0; i < actual.materials.size(); ++i) {
        const auto& [ha, a] = actual.materials[i];
        const auto& [hb, b] = reference.materials[i];
        CHECK(ha == hb && a.baseColor == b.baseColor && a.baseTexture == b.baseTexture && a.normalTexture == b.normalTexture);
        CHECK(a.metallic == b.metallic && a.roughness == b.roughness && a.emissive == b.emissive);
        CHECK(a.alpha == b.alpha && a.cutoff == b.cutoff && a.doubleSided == b.doubleSided && a.unlit == b.unlit);
        CHECK(a.distanceField == b.distanceField && a.shader == b.shader && a.params == b.params);
    }
    CHECK(actual.views.size() == reference.views.size());
    for (std::size_t i = 0; i < actual.views.size(); ++i) {
        const auto& v = actual.views[i];
        const auto& r = reference.views[i];
        CHECK(v.camera == r.camera && v.world == r.world);
        const auto& a = v.lens;
        const auto& b = r.lens;
        CHECK(a.orthographic == b.orthographic && a.fovY == b.fovY && a.height == b.height);
        CHECK(a.nearPlane == b.nearPlane && a.farPlane == b.farPlane && a.layers == b.layers);
        CHECK(a.viewport == b.viewport && a.order == b.order);
    }
    CHECK(actual.lights.size() == reference.lights.size());
    for (std::size_t i = 0; i < actual.lights.size(); ++i) {
        const auto& l = actual.lights[i];
        const auto& r = reference.lights[i];
        CHECK(l.entity == r.entity && l.position == r.position && l.direction == r.direction);
        const auto& a = l.light;
        const auto& b = r.light;
        CHECK(a.kind == b.kind && a.color == b.color && a.intensity == b.intensity && a.range == b.range);
        CHECK(a.inner == b.inner && a.outer == b.outer && a.castShadows == b.castShadows && a.natural == b.natural);
    }
    CHECK(actual.blendedBegin == reference.blendedBegin && actual.canvasBegin == reference.canvasBegin);
    CHECK(actual.items.size() == reference.items.size());
    for (std::size_t i = 0; i < actual.items.size(); ++i) {
        const auto& a = actual.items[i];
        const auto& b = reference.items[i];
        CHECK(a.entity == b.entity && a.pick == b.pick && a.pickable == b.pickable);
        CHECK(a.mesh == b.mesh && a.meshVersion == b.meshVersion && a.meshIndex == b.meshIndex && a.data == b.data);
        CHECK(a.slot == b.slot && a.part == b.part && a.first == b.first && a.count == b.count);
        CHECK(a.material == b.material && a.materialIndex == b.materialIndex);
        CHECK(a.world == b.world && a.bounds.low == b.bounds.low && a.bounds.high == b.bounds.high);
        CHECK(a.tint == b.tint && a.layers == b.layers && a.castShadows == b.castShadows && a.params == b.params);
        CHECK(a.canvas == b.canvas && a.layer == b.layer && a.order == b.order);
        CHECK(actual.item(a.pick) == (a.pickable ? &a : nullptr));
    }
    CHECK(actual.batches.size() == reference.batches.size());
    for (std::size_t i = 0; i < actual.batches.size(); ++i) {
        CHECK(actual.batches[i].begin == reference.batches[i].begin && actual.batches[i].end == reference.batches[i].end);
    }
    CHECK(actual.skipped.size() == reference.skipped.size());
    for (std::size_t i = 0; i < actual.skipped.size(); ++i) {
        const auto& a = actual.skipped[i];
        const auto& b = reference.skipped[i];
        CHECK(a.entity == b.entity && a.error.code == b.error.code && a.error.path == b.error.path && a.error.message == b.error.message);
    }
}

MeshData triangle() {
    MeshData m;
    m.positions = {{-1, -1, 0}, {1, -1, 0}, {0, 1, 0}};
    m.indices = {0, 1, 2};
    return m;
}

struct Scene {
    World world;
    Resources resources;
    MeshHandle mesh;
    MaterialHandle solid, glass;
    EntityHandle camera;

    Scene() {
        ok(install(world));
        auto tx = resources.begin();
        mesh = value(tx.mesh(triangle(), "triangle"));
        TextureData pixel;
        pixel.width = pixel.height = 1;
        pixel.pixels = {255, 0, 0, 255};
        MaterialData paint;
        paint.baseTexture = value(tx.texture(pixel, "red"));
        solid = value(tx.material(paint, "solid"));
        MaterialData transparent;
        transparent.alpha = AlphaMode::Blend;
        glass = value(tx.material(transparent, "glass"));
        ok(tx.commit());
        camera = node({0, 0, 10});
        Lens lens;
        lens.orthographic = true;
        lens.height = 10;
        ok(world.add(camera, lens));
    }
    EntityHandle node(Vec3 position) {
        auto e = value(world.create());
        ok(world.setTransform(e, Transform{position}));
        return e;
    }
    EntityHandle place(Vec3 position = {}) {
        auto e = node(position);
        MeshInstance instance;
        instance.mesh = mesh;
        instance.materials[0] = solid;
        ok(world.add(e, instance));
        return e;
    }
};

struct Differential {
    FrameExtractor extractor;
    std::uint64_t number = 0;

    std::shared_ptr<const Frame> next(Scene& s, std::optional<std::size_t> expected = {}) {
        ExtractionStats stats{-1, -1, 9999};
        // Run incremental first: the reference must not warm the world's transform cache for it.
        auto frame = value(extractor.extract(s.world, s.resources, ++number, &stats));
        auto reference = value(haniya::render::extract(s.world, s.resources, number));
        compare(*frame, *reference);
        CHECK(stats.transformsMs >= 0 && stats.sortMs >= 0);
        if (expected && stats.rebuiltItems != *expected)
            throw std::runtime_error("frame " + std::to_string(number) + ": rebuilt " + std::to_string(stats.rebuiltItems)
                                     + ", expected " + std::to_string(*expected));
        return frame;
    }
};

void motion() {
    Scene s;
    Differential d;
    std::vector<EntityHandle> trains;
    for (int i = 0; i < 1000; ++i) trains.push_back(s.place({float(i) * 3, 0, 0}));
    auto original = d.next(s, trains.size());
    CHECK(!d.next(s, 0)->items.blocksUnlike(original->items));
    ok(s.world.setTransform(s.camera, Transform{{3, 0, 10}}));
    auto cameraOnly = d.next(s, 0);
    CHECK(!cameraOnly->items.blocksUnlike(original->items));
    CHECK(value(cameraOnly->pick(0, 0, 0, 1)).entity == trains[1]);
    for (std::size_t i = 0; i < trains.size(); i += 2)
        ok(s.world.setTransform(trains[i], Transform{{float(i) * 3, 2, 0}}));
    CHECK(d.next(s, 500)->items.blocksUnlike(original->items) == 4);
    const auto before = d.next(s, 0);
    ok(s.world.setTransform(trains[300], Transform{{900, 3, 0}}));
    CHECK(d.next(s, 1)->items.blocksUnlike(before->items) == 1);  // The rest is shared, however many there are.
    for (std::size_t i = 0; i < trains.size(); ++i)
        ok(s.world.setTransform(trains[i], Transform{{float(i) * 3, 4, 0}}));
    d.next(s, trains.size());
    d.next(s, 0);
    CHECK(value(original->pick(0, 0, 0, 1)).entity == trains[0]);
}

void orderingAndWrites() {
    Scene s;
    Differential d;
    const auto left = s.place({-2, 0, 0}), right = s.place({2, 0, 1});
    const auto a = s.place(), b = s.place();
    ok(s.world.add(a, Canvas{0, 1}));
    ok(s.world.add(b, Canvas{0, 2}));
    ok(s.world.add(left, Light{}));
    auto* instance = s.world.find<MeshInstance>(left);
    instance->materials[0] = s.glass;
    s.world.find<MeshInstance>(right)->materials[0] = s.glass;
    auto first = d.next(s);
    CHECK(first->items.front().entity == left && value(first->pick(0, 0, 0, 1)).entity == b);
    ok(s.world.setTransform(s.camera, Transform{{-2, 0, -10}, {0, 1, 0, 0}}));  // From behind.
    CHECK(d.next(s, 0)->items.front().entity == right);
    ok(s.world.setTransform(s.camera, Transform{{0, 0, 10}}));
    s.world.find<Canvas>(a)->order = 3;
    CHECK(value(d.next(s)->pick(0, 0, 0, 1)).entity == a);
    s.world.find<Canvas>(b)->layer = 1;
    CHECK(value(d.next(s)->pick(0, 0, 0, 1)).entity == b);
    // Retain a writable pointer across extractions. No structural edit signals these writes.
    instance->materials[0] = s.solid;
    d.next(s, 1);
    instance->tint.a = .5f;
    d.next(s, 1);
    instance->params[3] = .75f;
    d.next(s);
    instance->pickable = false;
    d.next(s);
    instance->castShadows = false;
    d.next(s);
    instance->layers = 4;
    s.world.find<Lens>(s.camera)->layers = 4;
    s.world.find<Light>(left)->intensity = 3;
    d.next(s);
    d.next(s, 0);
    ok(s.world.remove<Canvas>(a));
    ok(s.world.remove<MeshInstance>(left)); // Swap-remove changes dense pool order.
    d.next(s);
    CHECK(value(first->pick(0, 0, 0, 1)).entity == b);
}

// A moving camera keeps the frame's layout until it really reorders the blended items.
void blendedLayout() {
    Scene s;
    Differential d;
    s.place({0, 0, -5});
    const auto left = s.place({-2, 0, 0}), right = s.place({2, 0, 0});
    for (auto e : {left, right}) s.world.find<MeshInstance>(e)->materials[0] = s.glass;
    const auto look = [&](float x, float yaw = .1f) { ok(s.world.setTransform(s.camera, Transform{{x, 0, 10}, {0, std::sin(yaw / 2), 0, std::cos(yaw / 2)}})); };
    look(-1);
    const auto first = d.next(s, 3);
    look(-2);
    const auto same = d.next(s, 0);
    CHECK(same->batchLayout == first->batchLayout && same->changesFrom == first->snapshot);
    CHECK(!same->items.blocksUnlike(first->items));
    ok(s.world.setTransform(left, Transform{{-2, .5f, 0}}));
    const auto moved = d.next(s, 1);
    CHECK(moved->batchLayout == first->batchLayout && moved->changesFrom == same->snapshot && moved->changedItems.size() == 1);
    look(-2, -.1f);
    ok(s.world.setTransform(left, Transform{{-2, 1, 0}}));
    const auto swapped = d.next(s, 1);
    CHECK(swapped->batchLayout != first->batchLayout && swapped->changesFrom == moved->snapshot);
    CHECK(swapped->items[1].entity == right && first->items[1].entity == left);
    CHECK(swapped->reordered.size() == 1 && swapped->reordered[0].first == 1 && swapped->reordered[0].from == std::vector<std::uint32_t>{2, 1});
    CHECK(swapped->changedItems == std::vector<std::uint32_t>{2} && swapped->items[2].entity == left);

    // Pieces of glass that lie in layers stay so, however far apart they are: distances to the camera would say otherwise.
    look(0, 0);
    ok(s.world.setTransform(left, Transform{{-9, 0, 1}}));
    ok(s.world.setTransform(right, Transform{{0, 0, .9f}}));
    CHECK(d.next(s, 2)->items[2].entity == left);
}

void hierarchy() {
    Scene s;
    Differential d;
    auto p = s.node({1, 0, 0}), q = s.node({-1, 0, 0});
    auto child = s.place(), leaf = s.place({0, 2, 0});
    s.place({4, 0, 0});
    ok(s.world.setParent(child, p, false));
    ok(s.world.setParent(leaf, child, false));
    d.next(s, 3);
    CHECK(s.world.cachedTransform(leaf));
    ok(s.world.setTransform(p, Transform{{2, 0, 0}, {}, {-2, 1, 1}}));
    CHECK(!s.world.cachedTransform(leaf));
    d.next(s, 2);
    ok(s.world.setParent(child, q, false));
    d.next(s, 2);
    ok(s.world.setTransform(p, Transform{}));
    d.next(s, 0);
    ok(s.world.setTransform(q, Transform{{0, 1, 0}}));
    d.next(s, 2);
    d.next(s, 0);
}

void identities() {
    Scene s, other;
    Differential d;
    const auto old = s.place(), foreign = other.place({3, 0, 0});
    CHECK(old.slot == foreign.slot && old.generation == foreign.generation);
    auto first = d.next(s);
    // Equal handle bits in another store must not retain the previous store's geometry.
    auto alternate = value(d.extractor.extract(s.world, other.resources, ++d.number));
    CHECK(alternate->items[0].data == other.resources.share(other.mesh));
    CHECK(alternate->items[0].data != first->items[0].data);
    const auto hit = value(first->pick(0, 0, 0, 1));
    CHECK(resolve(hit,s.world,other.resources)->code == ErrorCode::Expired);
    CHECK(value(d.next(other)->pick(0, .6f, 0, 1)).entity == foreign);
    auto expired = resolve(hit, other.world, other.resources);
    CHECK(expired && expired->code == ErrorCode::Expired);
    d.next(s);
    ok(s.world.destroy(old));
    CHECK(!s.world.cachedTransform(old) && !s.world.cachedTransform(foreign));
    const auto replacement = s.place();
    CHECK(old.slot == replacement.slot && old.generation != replacement.generation);
    auto fresh = value(d.next(s)->pick(0, 0, 0, 1));
    CHECK(fresh.entity == replacement && !resolve(fresh, s.world, s.resources));
    CHECK(value(first->pick(0, 0, 0, 1)).entity == old);
    expired = resolve(hit, s.world, s.resources);
    CHECK(expired && expired->code == ErrorCode::Expired);
    ok(s.world.destroy(replacement));
    CHECK(d.next(s)->items.empty());
}

void materialReload() {
    Scene s;
    Differential d;
    const auto a = s.place(), b = s.place({2,0,0}), c = s.place({4,0,0});
    s.world.find<MeshInstance>(c)->materials[0] = s.glass;
    auto original = d.next(s,3);
    auto tx = s.resources.begin();
    const auto replacement = value(tx.material({}, "new"));
    ok(tx.commit());
    d.next(s,0); // unrelated publication
    s.world.find<MeshInstance>(a)->materials[0] = replacement;
    s.world.find<MeshInstance>(b)->materials[0] = replacement;
    ok(s.resources.release(s.solid));
    auto updated = d.next(s,2);
    CHECK(updated->materialNames.front() == "new" && original->materialNames.front() == "solid");
    s.world.find<MeshInstance>(a)->materials[0] = s.glass;
    d.next(s,1); // split a binding
    s.world.find<MeshInstance>(b)->materials[0] = s.glass;
    CHECK(d.next(s,1)->materials.size() == 1); // merge
    ok(s.resources.release(s.glass));
    CHECK(d.next(s)->skipped.size() == 3);
}

void rangesAndReload() {
    Scene s;
    Differential d;
    const auto e = s.place();
    auto first = d.next(s, 1);
    const auto hit = value(first->pick(0, 0, 0, 1));
    MeshData split;
    split.positions = {{-3, -1, 0}, {-1, -1, 0}, {-2, 1, 0}, {1, -1, 0}, {3, -1, 0}, {2, 1, 0}};
    split.indices = {0, 1, 2, 3, 4, 5};
    split.submeshes = {{0, 3, 0}, {3, 3, 0}};
    auto staged = s.resources.begin();
    ok(staged.replace(s.mesh, split));
    d.next(s, 0);
    staged.rollback();
    d.next(s, 0);
    ok(resolve(hit, s.world, s.resources));
    auto tx = s.resources.begin();
    ok(tx.replace(s.mesh, split));
    ok(tx.commit());
    auto second = d.next(s, 2);
    CHECK(second->items.size() == 2 && second->batches.size() == 2);
    const auto left = value(second->pick(0, -.4f, 0, 1)), right = value(second->pick(0, .4f, 0, 1));
    CHECK(left.entity == e && right.entity == e && left.slot == right.slot && left.pick != right.pick);
    CHECK(left.triangle == 0 && right.triangle == 3 && left.meshVersion != hit.meshVersion);
    CHECK(second->pickAll(0, 0, 0, 1).empty());
    d.next(s, 0);
    ok(s.world.setTransform(e, Transform{{0, 2, 0}}));
    d.next(s, 2);
    CHECK(value(first->pick(0, 0, 0, 1)).meshVersion == hit.meshVersion);
    auto expired = resolve(hit, s.world, s.resources);
    CHECK(expired && expired->code == ErrorCode::Expired);
    ok(s.resources.release(s.mesh));
    auto stale = d.next(s);
    CHECK(stale->items.empty() && stale->skipped.size() == 1 && stale->skipped.front().entity == e);
    CHECK(value(second->pick(0, .4f, 0, 1)).triangle == 3);
}
}

int main() {
    try {
        motion();
        orderingAndWrites();
        blendedLayout();
        hierarchy();
        identities();
        materialReload();
        rangesAndReload();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
