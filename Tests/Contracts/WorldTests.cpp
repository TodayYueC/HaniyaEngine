#include <haniya/world/World.hpp>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>

using namespace haniya::world;
using haniya::base::axisAngle;
using haniya::base::codeName;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
struct Health { int value{}; };
struct Tag { std::string name; };
struct Velocity { Vec3 value{}; };

ErrorCode code(const Status& status) { return status ? status->code : ErrorCode::Unknown; }
template<class T> ErrorCode code(const Result<T>& result) {
    return std::holds_alternative<Error>(result) ? std::get<Error>(result).code : ErrorCode::Unknown;
}
EntityHandle make(World& world) { return std::get<EntityHandle>(world.create()); }
bool near(Vec3 a, Vec3 b, float eps = 1e-3f) { return haniya::base::length(a - b) <= eps; }
bool near(const Affine& a, const Affine& b, float eps = 1e-3f) {
    return near(a.axis[0], b.axis[0], eps) && near(a.axis[1], b.axis[1], eps) &&
           near(a.axis[2], b.axis[2], eps) && near(a.origin, b.origin, eps);
}
Affine worldOf(World& world, EntityHandle h) { return std::get<Affine>(world.worldTransform(h)); }

void registration(World& world) {
    CHECK(!world.registerComponent<Health>("game.Health"));
    CHECK(!world.registerComponent<Tag>("game.Tag"));
    CHECK(code(world.registerComponent<Health>("game.Other")) == ErrorCode::DuplicateComponent);
    CHECK(code(world.registerComponent<Velocity>("game.Health")) == ErrorCode::DuplicateComponent);
    CHECK(code(world.registerComponent<Velocity>("")) == ErrorCode::InvalidValue);
    const auto h = make(world);
    CHECK(code(world.add(h, Velocity{})) == ErrorCode::MissingComponent);
    CHECK(code(world.each<Velocity>([](EntityHandle, Velocity&) {})) == ErrorCode::MissingComponent);
    CHECK(!world.destroy(h));
}

void removalOrder() {
    for (int victim : {0, 2, 4}) {
        World world;
        CHECK(!world.registerComponent<Health>("game.Health"));
        std::vector<EntityHandle> all;
        for (int i = 0; i < 5; ++i) {
            all.push_back(make(world));
            CHECK(!world.add(all.back(), Health{i}));
        }
        CHECK(!world.destroy(all[victim]));
        CHECK(world.size() == 4 && world.count<Health>() == 4);
        for (int i = 0; i < 5; ++i) {
            const auto* health = world.find<Health>(all[i]);
            CHECK((health == nullptr) == (i == victim));
            CHECK(!health || health->value == i);
        }
        std::map<std::uint32_t,int> seen;
        CHECK(!world.each<const Health>([&](EntityHandle h, const Health& v) { seen[h.slot] = v.value; }));
        CHECK(seen.size() == 4 && !seen.contains(all[victim].slot));
        for (auto [slot, value] : seen) CHECK(int(slot) == value);
    }
}

void slotReuse() {
    World world;
    CHECK(!world.registerComponent<Health>("game.Health"));
    const auto first = make(world);
    CHECK(!world.add(first, Health{7}));
    CHECK(!world.destroy(first));
    CHECK(!world.alive(first) && world.find<Health>(first) == nullptr);
    const auto second = make(world);
    CHECK(second.slot == first.slot && second.generation == first.generation + 1);
    CHECK(world.find<Health>(second) == nullptr);
    CHECK(!world.add(second, Health{9}));
    CHECK(world.find<Health>(first) == nullptr && world.find<Health>(second)->value == 9);
    CHECK(code(world.destroy(first)) == ErrorCode::StaleHandle);
    CHECK(code(world.add(first, Health{1})) == ErrorCode::StaleHandle);
    CHECK(code(world.setTransform(first, {})) == ErrorCode::StaleHandle);
    CHECK(code(world.worldTransform(first)) == ErrorCode::StaleHandle);
    CHECK(code(world.check({})) == ErrorCode::InvalidId);
    CHECK(code(world.check({world.id(), 99, 1})) == ErrorCode::StaleHandle);
    CHECK(world.find<Health>(second)->value == 9);
}

void crossWorld() {
    World a, b;
    CHECK(a.id() != b.id());
    CHECK(!a.registerComponent<Health>("game.Health") && !b.registerComponent<Health>("game.Health"));
    const auto ha = make(a), hb = make(b);
    CHECK(ha.slot == hb.slot && ha.generation == hb.generation);
    CHECK(!a.add(ha, Health{1}) && !b.add(hb, Health{2}));
    CHECK(code(b.check(ha)) == ErrorCode::ForeignHandle);
    CHECK(code(b.destroy(ha)) == ErrorCode::ForeignHandle);
    CHECK(b.find<Health>(ha) == nullptr && a.find<Health>(hb) == nullptr);
    CHECK(code(b.setParent(hb, ha)) == ErrorCode::ForeignHandle);
    CHECK(a.find<Health>(ha)->value == 1 && b.find<Health>(hb)->value == 2);
}

void queryLock() {
    World world;
    CHECK(!world.registerComponent<Health>("game.Health"));
    CHECK(!world.registerComponent<Tag>("game.Tag"));
    std::vector<EntityHandle> all;
    for (int i = 0; i < 100; ++i) {
        all.push_back(make(world));
        CHECK(!world.add(all.back(), Health{i}));
        if (i % 25 == 0) CHECK(!world.add(all.back(), Tag{"t" + std::to_string(i)}));
    }
    const auto version = world.structureVersion();
    int visits = 0;
    CHECK(!world.each<Health, const Tag>([&](EntityHandle h, Health& health, const Tag& tag) {
        ++visits;
        CHECK(tag.name == "t" + std::to_string(health.value));
        health.value += 1000;
        CHECK(world.locked());
        CHECK(code(world.destroy(h)) == ErrorCode::Locked);
        CHECK(code(world.create()) == ErrorCode::Locked);
        CHECK(code(world.remove<Tag>(h)) == ErrorCode::Locked);
        CHECK(code(world.add(all[1], Tag{})) == ErrorCode::Locked);
        CHECK(code(world.setParent(h, all[1])) == ErrorCode::Locked);
        CHECK(code(world.setTransform(h, {})) == ErrorCode::Locked);  // Adding is structural.
        int nested = 0;
        CHECK(!world.each<const Health>([&](EntityHandle, const Health&) { ++nested; }));
        CHECK(nested == 100);
    }));
    CHECK(visits == 4 && !world.locked());
    CHECK(world.structureVersion() == version);
    for (int i = 0; i < 100; ++i) CHECK(world.find<Health>(all[i])->value == i + (i % 25 == 0 ? 1000 : 0));
    try {
        auto ignored = world.each<Health>([](EntityHandle, Health&) { throw std::logic_error("stop"); });
        (void)ignored;
        CHECK(false);
    } catch (const std::logic_error&) {}
    CHECK(!world.locked() && !world.destroy(all[0]));
    CHECK(world.structureVersion() > version);
    int total = 0;
    std::size_t rows = 0;
    CHECK(!world.batch<Health>([&](std::span<const EntityHandle> handles, std::span<Health> values) {
        rows = handles.size();
        CHECK(handles.size() == values.size());
        for (std::size_t i = 0; i < values.size(); ++i) {
            CHECK(world.find<Health>(handles[i]) == &values[i]);
            values[i].value = 1;
            total += values[i].value;
        }
    }));
    CHECK(rows == 99 && total == 99 && world.find<Health>(all[50])->value == 1);
}

void components() {
    World world;
    CHECK(!world.registerComponent<Tag>("game.Tag"));
    const auto h = make(world);
    CHECK(!world.add(h, Tag{"a"}));
    CHECK(code(world.add(h, Tag{"b"})) == ErrorCode::DuplicateComponent && world.find<Tag>(h)->name == "a");
    CHECK(!world.remove<Tag>(h) && !world.has<Tag>(h));
    CHECK(code(world.remove<Tag>(h)) == ErrorCode::MissingComponent);
    World limited(Limits{2});
    make(limited);
    const auto second = make(limited);
    CHECK(code(limited.create()) == ErrorCode::Exhausted && limited.size() == 2);
    CHECK(!limited.destroy(second));
    CHECK(!std::holds_alternative<Error>(limited.create()));
    for (auto c : {ErrorCode::ForeignHandle, ErrorCode::MissingComponent, ErrorCode::DuplicateComponent,
                   ErrorCode::Locked, ErrorCode::Cycle, ErrorCode::InvalidValue})
        CHECK(codeName(c) != "unknown");
}

void transforms() {
    World world;
    const auto root = make(world), child = make(world), leaf = make(world);
    CHECK(!world.setTransform(root, {{10, 0, 0}, axisAngle({0, 0, 1}, 1.5707964f), {2, 2, 2}}));
    CHECK(!world.setTransform(child, {{1, 0, 0}, {}, {1, 1, 1}}));
    CHECK(!world.setParent(child, root, false));
    CHECK(!world.setParent(leaf, child, false));  // No Transform: identity local.
    CHECK(near(worldOf(world, child).origin, {10, 2, 0}));
    CHECK(near(worldOf(world, leaf).origin, {10, 2, 0}));
    CHECK(!world.setTransform(root, {{0, 5, 0}, {}, {1, 1, 1}}));
    CHECK(near(worldOf(world, leaf).origin, {1, 5, 0}));
    CHECK(world.children(root) == std::vector<EntityHandle>{child});
    CHECK(world.parent(leaf) == child && !world.parent(root));

    CHECK(code(world.setParent(root, leaf)) == ErrorCode::Cycle);
    CHECK(code(world.setParent(root, root)) == ErrorCode::Cycle);
    CHECK(world.parent(root) == std::nullopt);
    for (Transform bad : {Transform{{NAN, 0, 0}}, Transform{{}, {0, 0, 0, 2}}, Transform{{}, {}, {INFINITY, 1, 1}}})
        CHECK(code(world.setTransform(root, bad)) == ErrorCode::InvalidValue);
    CHECK(near(worldOf(world, leaf).origin, {1, 5, 0}));

    // Keep world pose when moving under a rotated, scaled parent.
    const auto other = make(world);
    CHECK(!world.setTransform(other, {{-3, 4, 1}, axisAngle({0, 1, 0}, 0.7f), {0.5f, 0.5f, 0.5f}}));
    const auto before = worldOf(world, child);
    CHECK(!world.setParent(child, other));
    CHECK(near(worldOf(world, child), before) && world.parent(child) == other);
    CHECK(!world.setParent(child, std::nullopt));
    CHECK(near(worldOf(world, child), before) && world.children(other).empty());

    // Non-uniform parent plus rotated child would shear. The call fails without changes.
    const auto stretched = make(world), spun = make(world);
    CHECK(!world.setTransform(stretched, {{}, {}, {1, 3, 1}}));
    CHECK(!world.setTransform(spun, {{}, axisAngle({0, 0, 1}, 0.5f), {1, 1, 1}}));
    CHECK(code(world.setParent(spun, stretched)) == ErrorCode::InvalidValue);
    CHECK(!world.parent(spun));
    CHECK(!world.setParent(spun, stretched, false));
    CHECK(near(worldOf(world, spun).axis[0], {std::cos(0.5f), 3*std::sin(0.5f), 0}));

    // Children are appended in order and die with their parent.
    const auto a = make(world), b = make(world), c = make(world);
    for (auto h : {a, b, c}) CHECK(!world.setParent(h, other));
    CHECK(world.children(other) == (std::vector<EntityHandle>{a, b, c}));
    CHECK(!world.setParent(b, std::nullopt) && world.children(other) == (std::vector<EntityHandle>{a, c}));
    CHECK(!world.setParent(b, other) && world.children(other) == (std::vector<EntityHandle>{a, c, b}));
    CHECK(!world.setParent(child, root));
    const auto count = world.size();
    CHECK(!world.destroy(root));
    CHECK(world.size() == count - 3 && !world.alive(child) && !world.alive(leaf));
    const auto reused = make(world);
    CHECK(reused.slot == root.slot && world.children(reused).empty() && !world.parent(reused));
    CHECK(near(worldOf(world, reused).origin, {0, 0, 0}));
}

// What readers skip because it stayed where it was.
void movesAndChanges() {
    World world;
    const auto root = make(world), child = make(world), other = make(world);
    CHECK(!world.setParent(child, root, false));
    auto since = world.moves();
    CHECK(!world.movedSince(root, since) && !world.movedSince(child, since) && !world.changedSince(root, since));
    CHECK(!world.setTransform(root, {{1, 0, 0}}));
    CHECK(world.moves() > since && world.movedSince(root, since) && world.movedSince(child, since) && !world.movedSince(other, since));
    CHECK(!world.changedSince(child, since));
    since = world.moves();
    CHECK(!world.setTransform(child, {{0, 1, 0}}) && world.movedSince(child, since) && !world.movedSince(root, since));
    since = world.moves();
    const auto leaf = make(world);
    CHECK(!world.setParent(leaf, child, false));  // Something new hangs on both.
    CHECK(world.changedSince(child, since) && world.changedSince(root, since) && world.movedSince(leaf, since) && !world.changedSince(other, since));
    since = world.moves();
    CHECK(!world.destroy(leaf) && world.changedSince(root, since) && !world.changedSince(other, since));
}

void deepChain() {
    World world;
    std::vector<EntityHandle> chain;
    for (int i = 0; i < 20000; ++i) {
        chain.push_back(make(world));
        CHECK(!world.setTransform(chain.back(), {{1, 0, 0}}));
        if (i) CHECK(!world.setParent(chain.back(), chain[i - 1], false));
    }
    CHECK(near(worldOf(world, chain.back()).origin, {20000, 0, 0}, 1e-1f));
    CHECK(!world.setTransform(chain[0], {{-19999, 0, 0}}));
    world.updateTransforms();
    CHECK(near(worldOf(world, chain.back()).origin, {0, 0, 0}, 1e-1f));
    CHECK(!world.destroy(chain[0]) && world.size() == 0);
}

void decomposition() {
    for (const Transform& t : {Transform{{1, 2, 3}, axisAngle({1, 2, 3}, 2.5f), {2, 3, 4}},
                               Transform{{0, 0, 0}, axisAngle({0, 1, 0}, 3.1f), {-1, 1, 1}},
                               Transform{{5, 0, 0}, axisAngle({1, 0, 0}, -1.f), {0.25f, 1, 8}}}) {
        const auto back = Transform::decompose(t.matrix());
        CHECK(back && near(back->matrix(), t.matrix()));
    }
    Affine sheared;
    sheared.axis[1] = {0.5f, 1, 0};
    CHECK(!Transform::decompose(sheared));
    Affine flat;
    flat.axis[2] = {};
    CHECK(!Transform::decompose(flat) && !flat.inverse());
    const Transform t{{1, 2, 3}, axisAngle({0, 1, 1}, 1.f), {2, 2, 2}};
    CHECK(near(*t.matrix().inverse() * t.matrix(), Affine{}));
}

void scale() {
    World world;
    CHECK(!world.registerComponent<Velocity>("game.Velocity"));
    for (int i = 0; i < 100000; ++i) {
        const auto h = make(world);
        CHECK(!world.add(h, Velocity{{1, 0, 0}}));
        CHECK(!world.setTransform(h, {}));
    }
    std::vector<std::pair<EntityHandle,Vec3>> moves;
    CHECK(!world.each<const Velocity, const Transform>([&](EntityHandle h, const Velocity& v, const Transform& t) {
        moves.emplace_back(h, t.position + v.value);
    }));
    for (auto [h, p] : moves) CHECK(!world.setTransform(h, {p}));
    world.updateTransforms();
    CHECK(moves.size() == 100000 && near(worldOf(world, moves[777].first).origin, {1, 0, 0}));
}
}

void records() {
    World world;
    const auto type = std::get<std::uint32_t>(world.registerRecord("game.Signal", 2));
    CHECK(code(world.registerRecord("game.Signal", 1)) == ErrorCode::DuplicateComponent);
    CHECK(code(world.registerRecord("game.Empty", 0)) == ErrorCode::OutOfRange);
    CHECK(world.typeNamed("game.Signal") == type && world.recordPool(type)->stride() == 2);
    const auto a = make(world), b = make(world);
    const double good[2]{12, 0.5}, nan[2]{NAN, 1}, three[3]{1, 2, 3};
    CHECK(code(world.addRecord(type, a, three)) == ErrorCode::InvalidValue);
    CHECK(code(world.addRecord(type, a, nan)) == ErrorCode::InvalidValue && !world.record(type, a));
    CHECK(!world.addRecord(type, a, good) && !world.addRecord(type, b, good));
    CHECK(code(world.addRecord(type, a, good)) == ErrorCode::DuplicateComponent);
    world.record(type, b)[1] = 9;
    CHECK(!world.setTransform(b, {}));
    std::vector<EntityHandle> joined;
    const std::uint32_t both[2]{type, std::uint32_t(*world.typeNamed("core.Transform"))};
    CHECK(!world.join(both, [&](EntityHandle h) {
        joined.push_back(h);
        CHECK(world.locked());
    }));
    CHECK(joined == std::vector<EntityHandle>{b});
    // Reshape keeps rows and appends a default.
    CHECK(!world.reshapeRecord(type, 3, [](const double* old, double* fresh) {
        fresh[0] = old[0];
        fresh[1] = old[1];
        fresh[2] = -1;
    }));
    CHECK(world.record(type, b)[1] == 9 && world.record(type, b)[2] == -1 && world.recordPool(type)->stride() == 3);
    CHECK(!world.destroy(a) && world.recordPool(type)->size() == 1);
    CHECK(code(world.removeRecord(type, a)) == ErrorCode::StaleHandle);
    CHECK(!world.removeRecord(type, b) && !world.record(type, b));
    CHECK(code(world.unregisterRecord(*world.typeNamed("core.Transform"))) == ErrorCode::MissingComponent);
    CHECK(!world.addRecord(type, b, three) && !world.unregisterRecord(type));
    CHECK(!world.hasComponentName("game.Signal") && !world.record(type, b) && code(world.addRecord(type, b, three)) == ErrorCode::MissingComponent);
}

int main() {
    World world;
    registration(world);
    removalOrder();
    slotReuse();
    crossWorld();
    queryLock();
    components();
    transforms();
    movesAndChanges();
    deepChain();
    decomposition();
    scale();
    records();
}
