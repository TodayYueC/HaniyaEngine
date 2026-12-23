// Pictures between two steps: even movement for everything drawn, and jumps that stay jumps.
#include <haniya/render/Frame.hpp>
#include <cmath>
#include <iostream>
#include <optional>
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
bool near(float a, float b, float by = 1e-4f) { return std::abs(a - b) < by; }
Quat about(Vec3 axis, float angle) {
    return {axis.x * std::sin(angle / 2), axis.y * std::sin(angle / 2), axis.z * std::sin(angle / 2), std::cos(angle / 2)};
}

struct Scene {
    Resources resources;
    World world;
    Motion motion;
    FrameExtractor extractor;
    MeshInstance look;
    EntityHandle camera, light, body, child;
    std::uint64_t number = 0;

    Scene() {
        MeshData m;
        m.positions = {{-1, -1, 0}, {1, -1, 0}, {0, 1, 0}};
        m.indices = {0, 1, 2};
        auto tx = resources.begin();
        look.mesh = value(tx.mesh(m, "triangle"));
        look.materials[0] = value(tx.material({}, "plain"));
        ok(tx.commit());
        ok(install(world));
        const auto place = [&](auto component) {
            const auto e = value(world.create());
            ok(world.setTransform(e, {}));
            ok(world.add(e, component));
            return e;
        };
        camera = place(Lens{});
        light = place(Light{});
        body = place(look);
        child = place(look);
        ok(world.setParent(child, body, false));
        ok(world.setTransform(child, {{2, 0, 0}, {}, {1, 1, 1}}));
    }
    void at(EntityHandle e, Transform t) { ok(world.setTransform(e, t)); }
    std::shared_ptr<const Frame> frame(float alpha) {
        return value(extractor.extract(world, resources, ++number, nullptr, 0, &motion, alpha));
    }
    static const DrawItem& item(const Frame& f, EntityHandle e) {
        for (const auto& i : f.items)
            if (i.entity == e) return i;
        throw std::runtime_error("entity is not drawn");
    }
};

void evenMovement() {
    Scene s;
    s.motion.record(s.world);
    CHECK(s.frame(.5f)->views[0].world.origin == Vec3{});
    // 60 steps shown by 144 pictures a second: every picture moves on by the same distance.
    float shown = 0, clock = 0;
    int step = 0, pictures = 0;
    while (step < 30) {
        clock += 60.f / 144.f;
        for (; clock >= 1; --clock) {
            ++step;
            const Transform t{{float(step), 0, 0}, {}, {1, 1, 1}};
            s.at(s.body, t);
            s.at(s.light, t);
            s.at(s.camera, t);
            s.world.find<Lens>(s.camera)->fovY = 1 + .01f * float(step);
            s.motion.record(s.world);
        }
        const auto f = s.frame(clock);
        const float x = Scene::item(*f, s.body).world.origin.x;
        if (step >= 2) {
            CHECK(near(x - shown, 60.f / 144.f, 1e-3f));
            CHECK(near(Scene::item(*f, s.child).world.origin.x, x + 2, 1e-3f) && near(f->lights[0].position.x, x, 1e-3f));
            CHECK(near(f->views[0].world.origin.x, x, 1e-3f) && near(f->views[0].lens.fovY, 1 + .01f * x, 1e-3f));
            CHECK(near((Scene::item(*f, s.body).bounds.low.x + Scene::item(*f, s.body).bounds.high.x) / 2, x, 1e-3f));
            CHECK(!f->cut && f->jumps.empty());
            ++pictures;
        }
        shown = x;
    }
    CHECK(pictures > 60);
    CHECK(Scene::item(*s.frame(1), s.body).world.origin.x == 30);  // the present state is untouched
    // What stopped is shown where it is, at any time between steps.
    s.motion.record(s.world);
    CHECK(Scene::item(*s.frame(.3f), s.body).world.origin.x == 30);
}

void turning() {
    Scene s;
    const Vec3 axis{0, .6f, .8f};
    s.at(s.body, {{}, about(axis, .2f), {1, 2, 1}});
    s.motion.record(s.world);
    s.at(s.body, {{}, about(axis, 1.8f), {1, 2, -1}});  // mirrored: no rotation leads there
    s.motion.record(s.world);
    (void)s.frame(.5f);
    s.at(s.body, {{}, about(axis, .4f), {1, 2, 1}});
    s.motion.record(s.world);
    s.at(s.body, {{4, 0, 0}, about(axis, 1.6f), {1, 4, 1}});
    s.motion.record(s.world);
    const auto expected = Transform{{1, 0, 0}, about(axis, .7f), {1, 2.5f, 1}}.matrix();
    const auto shown = Scene::item(*s.frame(.25f), s.body).world;
    for (int c = 0; c < 3; ++c) CHECK(length(shown.axis[c] - expected.axis[c]) < 1e-4f);
    CHECK(near(shown.origin.x, 1));
}

void jumping() {
    Scene s;
    s.motion.record(s.world);
    s.at(s.body, {{100, 0, 0}, {}, {1, 1, 1}});
    s.at(s.light, {{1, 0, 0}, {}, {1, 1, 1}});
    s.motion.record(s.world, std::array{s.body});
    auto f = s.frame(.25f);
    CHECK(Scene::item(*f, s.body).world.origin.x == 100 && Scene::item(*f, s.child).world.origin.x == 102);
    CHECK(near(f->lights[0].position.x, .25f) && f->jumps.size() == 2 && !f->cut);
    CHECK(s.frame(.75f)->jumps.empty());  // told once
    // Two steps between pictures: the jump in the first one is not lost.
    s.at(s.camera, {{0, 50, 0}, {}, {1, 1, 1}});
    s.motion.record(s.world, std::array{s.camera});
    s.at(s.camera, {{0, 51, 0}, {}, {1, 1, 1}});
    s.motion.record(s.world);
    f = s.frame(.5f);
    CHECK(f->cut && f->jumps.empty() && near(f->views[0].world.origin.y, 50.5f));
    CHECK(!s.frame(.6f)->cut);
    // A new entity in the slot of an old one does not come from where that one was.
    ok(s.world.destroy(s.child));
    const auto fresh = value(s.world.create());
    CHECK(fresh.slot == s.child.slot);
    s.at(fresh, {{-9, 0, 0}, {}, {1, 1, 1}});
    ok(s.world.add(fresh, s.look));
    s.motion.record(s.world);
    CHECK(Scene::item(*s.frame(.5f), fresh).world.origin.x == -9);
}

// Many at once: whoever stands below one that jumps comes along, across parents that are not drawn; nobody else does.
void jumpingFamilies() {
    Scene s;
    constexpr int Count = 300;
    struct Family { EntityHandle root, middle, leaf, brother; };
    std::vector<Family> all;
    const auto node = [&](std::optional<EntityHandle> parent, bool drawn) {
        const auto e = value(s.world.create());
        ok(s.world.setTransform(e, {}));
        if (drawn) ok(s.world.add(e, s.look));
        if (parent) ok(s.world.setParent(e, *parent, false));
        return e;
    };
    for (int i = 0; i < Count; ++i) {
        Family f;
        f.root = node({}, i % 2);
        f.middle = node(f.root, false);
        f.leaf = node(f.middle, true);
        f.brother = node(f.root, true);
        all.push_back(f);
    }
    s.motion.record(s.world);
    for (int step = 1; step < 4; ++step) {
        std::vector<EntityHandle> jumped;
        for (int i = 0; i < Count; ++i) {
            s.at(all[i].root, {{8.f * float(step), 0, 0}, {}, {1, 1, 1}});
            if ((i + step) % 3 == 0) jumped.push_back(all[i].root);
            if ((i + step) % 3 == 1) jumped.push_back(all[i].middle);
        }
        // One that is gone names nobody, even when its slot is in use again.
        const auto gone = node({}, false);
        ok(s.world.destroy(gone));
        const auto heir = node({}, true);
        CHECK(heir.slot == gone.slot);
        jumped.push_back(gone);
        s.motion.record(s.world, jumped);
        const auto f = s.frame(.25f);
        const float now = 8.f * float(step), between = now - 6;
        std::size_t jumps = 0;
        for (int i = 0; i < Count; ++i) {
            const auto x = [&](EntityHandle e) { return Scene::item(*f, e).world.origin.x; };
            const bool whole = (i + step) % 3 == 0, half = (i + step) % 3 == 1;
            CHECK(near(x(all[i].leaf), whole || half ? now : between) && near(x(all[i].brother), whole ? now : between));
            if (i % 2) CHECK(near(x(all[i].root), whole ? now : between));
            jumps += whole ? 2 + i % 2 : half;
        }
        CHECK(f->jumps.size() == jumps);
        ok(s.world.destroy(heir));
    }
}
}  // namespace

int main() try {
    evenMovement();
    turning();
    jumping();
    jumpingFamilies();
    std::cout << "MotionTests passed\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
