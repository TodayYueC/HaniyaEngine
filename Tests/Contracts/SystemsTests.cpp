#include <haniya/systems/Audio.hpp>
#include <haniya/systems/Physics.hpp>
#include <haniya/systems/Presentation.hpp>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace haniya::systems;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
template<class T> T value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
void ok(const Status& status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}
Vec3 at(World& world, EntityHandle h) { return value(world.worldTransform(h)).origin; }
bool near(Vec3 a, Vec3 b, float eps = 1e-4f) { return haniya::base::length(a - b) <= eps; }

struct Rig {
    World world;
    Simulation simulation{world};
    std::unique_ptr<Physics> physics;

    explicit Rig(std::vector<System> game = {}) {
        physics = value(Physics::install(simulation));
        ok(installPresentation(simulation));
        ok(installAudio(simulation));
        for (auto& system : game) ok(simulation.addSystem(std::move(system)));
        ok(simulation.start());
    }
    EntityHandle body(Vec3 position, Collider collider, Vec3 velocity = {}) {
        const auto h = value(world.create());
        ok(world.setTransform(h, {position}));
        ok(world.add(h, collider));
        if (velocity != Vec3{}) ok(world.add(h, Motion{velocity}));
        return h;
    }
    StepReport step() { return value(simulation.step()); }
    const Error& halt() {
        auto result = simulation.step();
        CHECK(std::holds_alternative<Error>(result) && simulation.halted());
        return *simulation.halted();
    }
};

const Collider kinematic{Collider::Kind::Kinematic};
const Collider wall{Collider::Kind::Static};

void walls() {
    Rig rig;
    auto& world = rig.world;
    const auto mover = rig.body({0, 0, 0}, kinematic, {60, 0, 0});  // One unit per tick.
    const auto first = rig.body({3, 0, 0}, wall);
    rig.step();
    CHECK(near(at(world, mover), {1, 0, 0}) && rig.simulation.read<Contact>().empty());
    rig.step();
    const auto contacts = rig.simulation.read<Contact>();
    CHECK(contacts.size() == 1 && contacts[0].mover == mover && contacts[0].obstacle == first);
    CHECK(contacts[0].normal == Vec3{-1, 0, 0} && near(at(world, mover), {2, 0, 0}));
    rig.step();
    CHECK(near(at(world, mover), {2, 0, 0}) && rig.physics->stats().rebuilds == 1);

    // Removing a collider at runtime rebuilds the static set.
    ok(world.remove<Collider>(first));
    rig.step();
    CHECK(near(at(world, mover), {3, 0, 0}) && rig.physics->stats().rebuilds == 2 && rig.physics->stats().statics == 0);
    const auto second = rig.body({6, 0, 0}, wall);
    for (int i = 0; i < 4; ++i) rig.step();
    CHECK(near(at(world, mover), {5, 0, 0}) && rig.simulation.read<Contact>()[0].obstacle == second);
    // Moving a static is noticed without any structural change.
    ok(world.setTransform(second, {{7, 0, 0}}));
    rig.step();
    CHECK(near(at(world, mover), {6, 0, 0}) && rig.physics->stats().rebuilds == 4);
    ok(world.destroy(second));
    rig.step();
    CHECK(near(at(world, mover), {7, 0, 0}) && rig.simulation.read<Contact>().empty());

    // A static added by commands during the run blocks from the next step on.
    Rig built({System{"builder", Phase::PreGame, {}, {}, {}, {}, [](StepContext& ctx) -> Status {
        if (ctx.tick().value != 1) return {};
        auto token = ctx.commands().spawn();
        ctx.commands().setTransform(token, {{4, 0, 0}});
        ctx.commands().add(token, Collider{Collider::Kind::Static});
        return {};
    }}});
    const auto runner = built.body({0, 0, 0}, kinematic, {60, 0, 0});
    for (int i = 0; i < 6; ++i) built.step();
    CHECK(near(at(built.world, runner), {3, 0, 0}));
}

void shapes() {
    Rig rig;
    auto& world = rig.world;
    // A flat mover sliding along a diamond keeps outside it.
    Collider diamond{Collider::Kind::Static, {1, 1, .5f}, true};
    const auto rotated = value(world.create());
    ok(world.setTransform(rotated, {{0, 0, 0}, haniya::base::axisAngle({0, 0, 1}, 0.785398f)}));
    ok(world.add(rotated, diamond));
    const auto slider = rig.body({-3, .3f, 0}, Collider{Collider::Kind::Kinematic, {.25f, .25f, .5f}, true}, {30, 0, 0});
    bool touched = false;
    for (int i = 0; i < 12; ++i) {
        rig.step();
        for (const auto& contact : rig.simulation.read<Contact>()) {
            touched = true;
            CHECK(contact.obstacle == rotated && contact.normal.x < 0 && contact.normal.y > 0);
        }
        CHECK(rig.physics->overlaps(world, slider).empty());
    }
    CHECK(touched && at(world, slider).y > .3f);

    // Overlap queries report statics around a kinematic placed inside them.
    const auto boxed = rig.body({10, 0, 0}, wall);
    const auto inside = rig.body({10.2f, 0, 0}, kinematic);
    CHECK(rig.physics->overlaps(world, inside) == std::vector<EntityHandle>{boxed});
    CHECK(rig.physics->overlaps(world, boxed).empty());

    // Plain motion follows the parent's space and dies with the parent.
    const auto parent = value(world.create());
    ok(world.setTransform(parent, {{20, 0, 0}, haniya::base::axisAngle({0, 0, 1}, 1.5707964f)}));
    ok(world.add(parent, Motion{{60, 0, 0}}));
    const auto child = value(world.create());
    ok(world.setTransform(child, {}));
    ok(world.setParent(child, parent, false));
    ok(world.add(child, Motion{{60, 0, 0}}));
    rig.step();
    CHECK(near(at(world, parent), {21, 0, 0}) && near(at(world, child), {21, 1, 0}, 1e-3f));  // Child moves along the parent's X, which is world Y.
    ok(world.destroy(parent));
    rig.step();
    CHECK(!world.alive(child));
}

void failures() {
    {
        Rig rig;
        const auto root = value(rig.world.create());
        ok(rig.world.setTransform(root, {}));
        const auto child = rig.body({}, kinematic, {1, 0, 0});
        ok(rig.world.setParent(child, root));
        const auto& error = rig.halt();
        CHECK(error.path == "systems.core.physics.slot " + std::to_string(child.slot));
        CHECK(error.message.find("roots") != std::string::npos);
    }
    {
        Rig rig;
        rig.body({}, wall, {1, 0, 0});
        CHECK(rig.halt().message.find("static colliders cannot have motion") != std::string::npos);
    }
    {
        Rig rig;
        const auto h = value(rig.world.create());
        ok(rig.world.add(h, Motion{{1, 0, 0}}));
        CHECK(rig.halt().message.find("needs core.Transform") != std::string::npos);
    }
    {
        Rig rig;
        rig.body({}, Collider{Collider::Kind::Static, {-1, 1, 1}});
        CHECK(rig.halt().path == "systems.core.physics.core.Collider");
    }
}

void camera() {
    Rig rig;
    auto& world = rig.world;
    const auto target = rig.body({0, 0, 0}, kinematic, {60, 0, 0});
    const auto eye = value(world.create());
    ok(world.setTransform(eye, {}));
    ok(world.add(eye, Camera{target, {0, 5, -10}, {0, 1, 0}}));
    rig.step();
    CHECK(near(at(world, eye), {1, 5, -10}) && near(world.find<Camera>(eye)->look, {1, 1, 0}));
    ok(world.destroy(target));
    rig.step();
    const auto lost = rig.simulation.read<CameraTargetLost>();
    CHECK(lost.size() == 1 && lost[0].camera == eye && lost[0].target == target);
    CHECK(!world.find<Camera>(eye)->follow.valid() && near(at(world, eye), {1, 5, -10}));
    rig.step();
    CHECK(rig.simulation.read<CameraTargetLost>().empty() && near(world.find<Camera>(eye)->look, {0, 1, 0}));
    // A new object in the old slot is never followed through the stale handle.
    const auto reused = rig.body({50, 0, 0}, wall);
    CHECK(reused.slot == target.slot);
    rig.step();
    CHECK(near(at(world, eye), {1, 5, -10}));

    Rig broken;
    const auto bad = value(broken.world.create());
    ok(broken.world.setTransform(bad, {}));
    ok(broken.world.add(bad, Camera{{}, {0, 0, 0}, {0, 0, 0}}));
    CHECK(broken.halt().message.find("nonzero view") != std::string::npos);
}

void sprites() {
    Rig rig;
    auto& world = rig.world;
    auto sheet = std::make_shared<SpriteSheet>(SpriteSheet{4, 2, {0, 1, 1}, Clip{4, 4, 2}, true});
    const auto hero = rig.body({0, 0, 0}, kinematic, {60, 0, 0});
    ok(world.add(hero, Sprite{sheet}));
    rig.body({3, 0, 0}, wall);
    std::vector<unsigned> frames;
    for (int i = 0; i < 4; ++i) {
        rig.step();
        frames.push_back(world.find<Sprite>(hero)->frame);
    }
    // Moving, moving into the wall, then blocked: the pose uses the displacement achieved.
    CHECK(frames == (std::vector<unsigned>{4, 4, 0, 0}) && !world.find<Sprite>(hero)->flipped);
    world.find<Motion>(hero)->velocity = {-60, 0, 0};
    rig.step();
    CHECK(world.find<Sprite>(hero)->frame == 4 && world.find<Sprite>(hero)->flipped);

    Rig broken;
    const auto h = value(broken.world.create());
    ok(broken.world.setTransform(h, {}));
    ok(broken.world.add(h, Sprite{std::make_shared<SpriteSheet>(SpriteSheet{2, 1, {1, 2, 1}})}));
    CHECK(broken.halt().path == "systems.core.sprite.prime.slot " + std::to_string(h.slot));
}

void audio() {
    AudioQueue queue(2);
    const EntityHandle a{1, 0, 1}, b{1, 1, 1};
    auto cues = queue.collect({0}, std::vector<AudioRequest>{{"hit", a, .5f}, {"hit", a, .8f, -.5f}, {"hit", b},
                                                            {"", a}, {"hit", a, NAN}, {"hit", a, 1, 2}});
    CHECK(cues == (std::vector<AudioCue>{{{0}, "hit", a, .8f, -.5f}, {{0}, "hit", b, 1, 0}}));
    CHECK(queue.merged() == 1 && queue.rejected() == 3);
    CHECK(queue.collect({1}, std::vector<AudioRequest>{{"hit", a}}).empty() && queue.suppressed() == 1);
    CHECK(queue.collect({2}, std::vector<AudioRequest>{{"hit", a}, {"step", a}}).size() == 2);

    // Contacts turn into one bump per mover and tick, even with two walls hit at once.
    Rig rig({System{"bumps", Phase::PostGame, {"core.Contact"}, {"core.Audio"}, {}, {}, [](StepContext& ctx) -> Status {
        for (const auto& contact : ctx.events<Contact>())
            if (auto error = ctx.emit(AudioRequest{"bump", contact.mover})) return error;
        return {};
    }}});
    const auto mover = rig.body({0, 0, 0}, kinematic, {60, 60, 0});
    rig.body({2.5f, 0, 0}, Collider{Collider::Kind::Static, {.5f, 5, .5f}});
    rig.body({0, 2.5f, 0}, Collider{Collider::Kind::Static, {5, .5f, .5f}});
    AudioQueue mixer;
    std::vector<std::size_t> requested, played;
    for (int i = 0; i < 3; ++i) {
        const auto report = rig.step();
        const auto requests = rig.simulation.read<AudioRequest>();
        const auto cues = mixer.collect(report.tick, requests);
        requested.push_back(requests.size());
        played.push_back(cues.size());
        for (const auto& cue : cues) CHECK(cue.source == mover && cue.tick == report.tick);
    }
    // Tick 1 reaches the corner and touches both walls; later ticks stay pressed into both.
    CHECK(requested == (std::vector<std::size_t>{0, 2, 2}) && played == (std::vector<std::size_t>{0, 1, 1}));
    CHECK(mixer.merged() == 2 && near(at(rig.world, mover), {1.5f, 1.5f, 0}));
}
}

int main() {
    try {
        walls();
        shapes();
        failures();
        camera();
        sprites();
        audio();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
