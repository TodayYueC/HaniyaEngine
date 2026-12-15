// A pure 2D transport game written only against the world, scheduler and systems. No object is
// named player and no v1 code is linked, so none of the old default rules can run.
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
struct Truck {
    std::vector<EntityHandle> route;  // Depots, visited in a loop.
    std::size_t next = 0;
    float speed = 120;
};
struct Depot { int stock = 0; };
struct Parcel { EntityHandle depot; };

template<class T> T value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
void ok(const Status& status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}

struct Transport {
    World world;
    Simulation simulation{world};
    std::unique_ptr<Physics> physics;
    EntityHandle truck{}, north{}, east{}, west{};
    AudioQueue audio;
    std::vector<AudioCue> heard;

    Transport() {
        physics = value(Physics::install(simulation));
        ok(installPresentation(simulation));
        ok(installAudio(simulation));
        ok(world.registerComponent<Truck>("game.Truck"));
        ok(world.registerComponent<Depot>("game.Depot"));
        ok(world.registerComponent<Parcel>("game.Parcel"));
        auto depot = [&](Vec3 at) {
            const auto h = value(world.create());
            ok(world.setTransform(h, {at}));
            ok(world.add(h, Depot{}));
            return h;
        };
        east = depot({100, 0, 0});
        north = depot({100, 100, 0});
        west = depot({-100, 0, 0});
        // A wall between the start and the west depot forces a detour through physics contacts.
        const auto wall = value(world.create());
        ok(world.setTransform(wall, {{-50, 0, 0}}));
        ok(world.add(wall, Collider{Collider::Kind::Static, {5, 20, .5f}, true}));
        truck = value(world.create());
        ok(world.setTransform(truck, {}));
        ok(world.add(truck, Collider{Collider::Kind::Kinematic, {5, 5, .5f}, true}));
        ok(world.add(truck, Motion{}));
        ok(world.add(truck, Truck{{east, north}}));

        ok(simulation.addSystem({"game.route", Phase::PreGame, {}, {"game.Truck"}, {}, {"game.drive"},
            [this](StepContext& ctx) -> Status {
                if (!ctx.actions().pressed("route.changed")) return {};
                auto* t = ctx.write<Truck>(truck);
                t->route = {west, east};
                t->next = 0;
                return {};
            }}));
        ok(simulation.addSystem({"game.drive", Phase::PreGame, {"core.Transform"}, {"core.Motion", "game.Truck"}, {}, {},
            [](StepContext& ctx) -> Status {
                std::vector<EntityHandle> trucks;
                if (auto error = ctx.each<const Truck>([&](EntityHandle h, const Truck&) { trucks.push_back(h); }))
                    return error;
                for (auto h : trucks) {
                    const auto& t = *ctx.read<Truck>(h);
                    const auto here = std::get<Affine>(ctx.worldTransform(h)).origin;
                    const auto goal = std::get<Affine>(ctx.worldTransform(t.route[t.next])).origin;
                    auto to = goal - here;
                    to.z = 0;
                    // Steer around the wall at x = -50: climb first while it blocks the straight line.
                    if ((here.x + 50) * (goal.x + 50) < 0 && std::abs(here.y) < 30) to = {0, 1, 0};
                    const auto length = haniya::base::length(to);
                    ctx.write<Motion>(h)->velocity = length > 1e-3f ? to * (t.speed / length) : Vec3{};
                }
                return {};
            }}));
        ok(simulation.addSystem({"game.deliver", Phase::PostGame, {"core.Transform"},
                                 {"game.Truck", "game.Depot", "core.Audio"}, {}, {},
            [](StepContext& ctx) -> Status {
                std::vector<EntityHandle> trucks;
                if (auto error = ctx.each<const Truck>([&](EntityHandle h, const Truck&) { trucks.push_back(h); }))
                    return error;
                for (auto h : trucks) {
                    auto& t = *ctx.write<Truck>(h);
                    const auto depot = t.route[t.next];
                    const auto here = std::get<Affine>(ctx.worldTransform(h)).origin;
                    const auto goal = std::get<Affine>(ctx.worldTransform(depot)).origin;
                    if (haniya::base::length(goal - here) > 3) continue;
                    ++ctx.write<Depot>(depot)->stock;
                    t.next = (t.next + 1) % t.route.size();
                    // Dynamic creation: a parcel marker appears at the depot from the next tick.
                    auto parcel = ctx.commands().spawn();
                    ctx.commands().setTransform(parcel, {goal + Vec3{0, 0, 1}});
                    ctx.commands().add(parcel, Parcel{depot});
                    if (auto error = ctx.emit(AudioRequest{"deliver", depot})) return error;
                }
                return {};
            }}));
        ok(simulation.start());
    }

    std::vector<std::uint64_t> run(int ticks, std::uint64_t changeAt) {
        ok(simulation.actions().queue({changeAt}, "route.changed", 1));
        std::vector<std::uint64_t> digests;
        for (int i = 0; i < ticks; ++i) {
            const auto report = value(simulation.step());
            for (auto& cue : audio.collect(report.tick, simulation.read<AudioRequest>())) heard.push_back(cue);
            const auto p = std::get<Affine>(world.worldTransform(truck)).origin;
            digests.push_back(std::uint64_t(std::llround(p.x * 1000)) * 31 + std::uint64_t(std::llround(p.y * 1000)));
        }
        return digests;
    }
    int stock(EntityHandle depot) const { return world.find<Depot>(depot)->stock; }
};
}

int main() {
    try {
        Transport first, second;
        const auto a = first.run(600, 200), b = second.run(600, 200);
        CHECK(a == b);
        const int delivered = first.stock(first.east) + first.stock(first.north) + first.stock(first.west);
        CHECK(first.stock(first.north) >= 1 && first.stock(first.west) >= 1 && first.stock(first.east) >= 2);
        CHECK(first.world.count<Parcel>() == std::size_t(delivered) && first.heard.size() == std::size_t(delivered));
        CHECK(first.physics->stats().statics == 1);
        // Nothing from the v1 module exists in this game.
        for (auto name : {"v1.State", "v1.Zone", "v1.Entity", "v1.Follow"}) CHECK(!first.world.hasComponentName(name));
        CHECK(first.simulation.order() == (std::vector<std::string>{
            "begin/core.sprite.prime", "pregame/game.route", "pregame/game.drive", "physics/core.physics",
            "postgame/core.camera", "postgame/core.sprite", "postgame/game.deliver"}));
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
