#include <haniya/world/Clock.hpp>
#include <haniya/world/Simulation.hpp>
#include <algorithm>
#include <stdexcept>
#include <string>

using namespace haniya::world;
using namespace std::chrono_literals;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
struct Velocity { float x{}; };
struct Score { int value{}; };
struct Health { int value{}; };
struct Despawned { EntityHandle who; float x{}; };
struct Ping { int n{}; };

ErrorCode code(const Status& status) { return status ? status->code : ErrorCode::Unknown; }
template<class T> const Error* failure(const Result<T>& result) { return std::get_if<Error>(&result); }
template<class T> T value(Result<T> result) {
    if (auto* error = failure(result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
System sys(std::string name, Phase phase, std::vector<std::string> reads, std::vector<std::string> writes,
           std::function<Status(StepContext&)> run, std::vector<std::string> after = {}) {
    return System{std::move(name), phase, std::move(reads), std::move(writes), std::move(after), {}, std::move(run)};
}

void clocks() {
    CHECK(failure(FixedClock::make(0)) && failure(FixedClock::make(60, 0)));
    auto clock = value(FixedClock::make(60, 8));
    std::uint32_t steps = 0;
    for (int i = 0; i < 60; ++i) steps += value(clock.advance(16'666'667ns)).steps;
    CHECK(steps == 60);
    const auto burst = value(clock.advance(1s));
    CHECK(burst.steps == 8 && burst.dropped > 860ms && burst.dropped < 870ms);
    CHECK(clock.droppedTotal() == burst.dropped);
    CHECK(failure(clock.advance(-1ns)) && failure(clock.advance(std::chrono::hours(2))));
    auto fifty = value(FixedClock::make(50, 8));
    const auto half = value(fifty.advance(10ms));
    CHECK(half.steps == 0 && half.alpha > 0.49f && half.alpha < 0.51f);
    CHECK(value(fifty.advance(10ms)).steps == 1);
}

void actions() {
    Actions input;
    CHECK(!input.queue({0}, "jump", 1));
    CHECK(code(input.queue({0}, "", 1)) == ErrorCode::InvalidValue);
    CHECK(code(input.queue({0}, "jump", NAN)) == ErrorCode::InvalidValue);
    input.sample({0});
    CHECK(input.pressed("jump") && input.down("jump") && !input.released("jump"));
    CHECK(code(input.queue({0}, "jump", 0)) == ErrorCode::OutOfRange);
    input.sample({1});
    CHECK(!input.pressed("jump") && input.down("jump"));
    CHECK(!input.queue({3}, "axis", 0.5f) && !input.queue({2}, "jump", 0) && !input.queue({3}, "axis", 0));
    input.sample({2});
    CHECK(input.released("jump") && !input.down("jump") && input.value("axis") == 0);
    input.sample({3});
    CHECK(input.value("axis") == 0 && !input.pressed("axis") && !input.released("axis"));
    const auto log = input.applied();
    CHECK(log.size() == 4 && log[2].tick.value == 3 && log[2].value == 0.5f && log[3].value == 0);
}

Status start(Simulation& simulation, std::vector<System> systems) {
    for (auto& system : systems)
        if (auto error = simulation.addSystem(std::move(system))) return error;
    return simulation.start();
}

void scheduling() {
    auto noop = [](StepContext&) -> Status { return {}; };
    {
        World world;
        Simulation simulation(world);
        const auto error = start(simulation, {sys("a", Phase::PreGame, {}, {}, noop, {"c"}),
                                              sys("b", Phase::PreGame, {}, {}, noop, {"a"}),
                                              sys("c", Phase::PreGame, {}, {}, noop, {"b"}),
                                              sys("d", Phase::PreGame, {}, {}, noop, {"a"})});
        CHECK(code(error) == ErrorCode::Cycle && error->message == "b -> c -> a -> b");
        CHECK(error->path == "schedule.pregame");
    }
    {
        World world;
        CHECK(!world.registerComponent<Health>("game.Health"));
        Simulation simulation(world);
        CHECK(code(start(simulation, {sys("x", Phase::PreGame, {}, {"game.Health"}, noop),
                                      sys("y", Phase::PreGame, {}, {"game.Health"}, noop)})) == ErrorCode::Conflict);
    }
    {
        World world;
        CHECK(!world.registerComponent<Health>("game.Health"));
        Simulation simulation(world);
        CHECK(!simulation.registerEvent<Ping>("game.Ping"));
        CHECK(code(simulation.registerEvent<Ping>("game.Other")) == ErrorCode::DuplicateComponent);
        CHECK(code(simulation.registerEvent<Despawned>("game.Health")) == ErrorCode::DuplicateComponent);
        CHECK(!start(simulation, {sys("z", Phase::PreGame, {}, {"game.Health", "game.Ping"}, noop),
                                  sys("y", Phase::PreGame, {}, {"game.Health", "game.Ping"}, noop, {"x"}),
                                  sys("x", Phase::PreGame, {}, {"game.Health"}, noop, {"z"}),
                                  sys("w", Phase::PreGame, {}, {"game.Ping"}, noop),
                                  sys("p", Phase::Publish, {"game.Health"}, {"game.Ping"}, noop),
                                  sys("b", Phase::Begin, {}, {}, noop)}));
        CHECK(simulation.order() == (std::vector<std::string>{"begin/b", "pregame/w", "pregame/z", "pregame/x",
                                                              "pregame/y", "publish/p"}));
        CHECK(code(simulation.addSystem(sys("late", Phase::PreGame, {}, {}, noop))) == ErrorCode::Locked);
    }
    for (auto bad : {sys("r", Phase::PreGame, {"game.Missing"}, {}, noop),
                     sys("r", Phase::PreGame, {}, {}, noop, {"ghost"}),
                     sys("r", Phase::PreGame, {}, {}, noop, {"later"}),
                     sys("r", Phase::Publish, {}, {"game.Health"}, noop)}) {
        World world;
        CHECK(!world.registerComponent<Health>("game.Health"));
        Simulation simulation(world);
        const auto error = start(simulation, {bad, sys("later", Phase::PostGame, {}, {}, noop)});
        CHECK(error && error->path == "systems.r");
    }
    World world;
    Simulation simulation(world);
    CHECK(code(simulation.addSystem(sys("", Phase::PreGame, {}, {}, noop))) == ErrorCode::InvalidValue);
    CHECK(code(simulation.addSystem(System{"empty"})) == ErrorCode::InvalidValue);
    CHECK(failure(simulation.step()));
}

// Spawns movers from input, moves them, despawns past x = 5 and counts despawns a tick later.
struct Game {
    World world;
    Simulation simulation{world};
    EntityHandle board{};

    explicit Game(const std::vector<ActionInput>& inputs) {
        CHECK(!world.registerComponent<Velocity>("game.Velocity"));
        CHECK(!world.registerComponent<Score>("game.Score"));
        board = value(world.create());
        CHECK(!world.add(board, Score{}));
        CHECK(!simulation.registerEvent<Despawned>("game.Despawned"));
        for (const auto& input : inputs) CHECK(!simulation.actions().queue(input.tick, input.action, input.value));
        CHECK(!start(simulation, {
            sys("spawner", Phase::PreGame, {}, {}, [](StepContext& ctx) -> Status {
                if (!ctx.actions().pressed("spawn")) return {};
                auto token = ctx.commands().spawn();
                ctx.commands().add(token, Velocity{ctx.actions().value("spawn")});
                ctx.commands().setTransform(token, {});
                return {};
            }),
            sys("movement", Phase::Physics, {"game.Velocity"}, {"core.Transform"}, [](StepContext& ctx) -> Status {
                std::vector<std::pair<EntityHandle, Transform>> moves;
                if (auto error = ctx.each<const Velocity, const Transform>(
                        [&](EntityHandle h, const Velocity& v, const Transform& t) {
                            auto next = t;
                            next.position.x += v.x * ctx.dt() * 60;
                            moves.emplace_back(h, next);
                        }))
                    return error;
                for (auto& [h, t] : moves)
                    if (auto error = ctx.setTransform(h, t)) return error;
                return {};
            }),
            sys("reaper", Phase::PostGame, {"core.Transform"}, {"game.Despawned"}, [](StepContext& ctx) -> Status {
                std::vector<Despawned> gone;
                if (auto error = ctx.each<const Transform>([&](EntityHandle h, const Transform& t) {
                        if (t.position.x > 5) gone.push_back({h, t.position.x});
                    }))
                    return error;
                std::sort(gone.begin(), gone.end(), [](auto& a, auto& b) { return a.who.slot < b.who.slot; });
                for (auto& event : gone) {
                    ctx.commands().destroy(event.who);
                    if (auto error = ctx.emit(event)) return error;
                }
                return {};
            }),
            sys("scorer", Phase::PostGame, {"game.Despawned"}, {"game.Score"}, [this](StepContext& ctx) -> Status {
                const auto events = ctx.events<Despawned>();
                if (auto* score = ctx.write<Score>(board)) score->value += int(events.size());
                return {};
            }),
        }));
    }

    std::uint64_t digest() {
        std::uint64_t hash = 1469598103934665603ull;
        auto mix = [&](std::uint64_t v) { hash = (hash ^ v) * 1099511628211ull; };
        auto rows = world.each<const Transform, const Velocity>([&](EntityHandle h, const Transform& t, const Velocity& v) {
            mix(h.slot);
            mix(h.generation);
            mix(std::uint64_t(std::int64_t(t.position.x * 1000)));
            mix(std::uint64_t(std::int64_t(v.x * 1000)));
        });
        CHECK(!rows);
        mix(std::uint64_t(world.find<Score>(board)->value));
        return hash;
    }

    std::vector<std::uint64_t> run(int ticks) {
        std::vector<std::uint64_t> digests;
        for (int i = 0; i < ticks; ++i) {
            value(simulation.step());
            digests.push_back(digest());
        }
        return digests;
    }
};

void replay() {
    std::vector<ActionInput> script;
    for (std::uint64_t t : {0, 3, 7, 30, 31, 60, 61, 62})
        script.push_back({{t}, "spawn", float(t % 5 + 1) / 10.f});
    for (std::uint64_t t : {1, 5, 8, 35, 40, 70, 71, 72}) script.push_back({{t}, "spawn", 0});
    Game first(script), second(script);
    const auto a = first.run(200), b = second.run(200);
    CHECK(a == b);
    CHECK(first.world.find<Score>(first.board)->value == 5 && first.world.size() == 1);
    std::vector<ActionInput> log(first.simulation.actions().applied().begin(), first.simulation.actions().applied().end());
    Game replayed(log);
    CHECK(replayed.run(200) == a);
    auto changed = script;
    changed[2].value = 0.9f;
    Game third(changed);
    const auto c = third.run(200);
    const auto mismatch = std::mismatch(a.begin(), a.end(), c.begin());
    CHECK(mismatch.first - a.begin() == 7);
}

struct Fixture {
    World world;
    EntityHandle parent{}, child{}, gone{};
    std::function<Status(Fixture&, StepContext&)> body;
    Simulation simulation{world};

    explicit Fixture(std::function<Status(Fixture&, StepContext&)> run, std::vector<std::string> writes = {})
        : body(std::move(run)) {
        CHECK(!world.registerComponent<Health>("game.Health"));
        parent = value(world.create());
        child = value(world.create());
        CHECK(!world.setParent(child, parent));
        CHECK(!world.add(parent, Health{3}));
        gone = value(world.create());
        CHECK(!world.destroy(gone));
        CHECK(!start(simulation, {sys("planner", Phase::PreGame, {}, std::move(writes),
                                      [this](StepContext& ctx) { return body(*this, ctx); })}));
    }
};

void expectHalt(ErrorCode expected, const std::string& path, std::function<Status(Fixture&, StepContext&)> body,
                std::vector<std::string> writes = {}) {
    Fixture f(std::move(body), std::move(writes));
    const auto version = f.world.structureVersion();
    const auto stepped = f.simulation.step();
    const auto* error = failure(stepped);
    if (!error || error->code != expected || error->path != path)
        throw std::runtime_error("expected " + path + ", got " + (error ? error->path + " " + error->message : "success"));
    CHECK(!error->message.empty() && f.simulation.halted());
    CHECK(f.world.structureVersion() == version && f.world.size() == 2 && !f.world.locked());
    CHECK(failure(f.simulation.step()) && f.simulation.tick().value == 0);
}

void commits() {
    // The spawn before the bad destroy is not applied either.
    expectHalt(ErrorCode::StaleHandle, "commands.planner[1].target", [](Fixture& f, StepContext& ctx) -> Status {
        ctx.commands().spawn();
        ctx.commands().destroy(f.gone);
        return {};
    });
    expectHalt(ErrorCode::StaleHandle, "commands.planner[1].target", [](Fixture& f, StepContext& ctx) -> Status {
        ctx.commands().destroy(f.parent);
        ctx.commands().setTransform(f.child, {});
        return {};
    });
    expectHalt(ErrorCode::InvalidId, "commands.planner[0].target", [](Fixture&, StepContext& ctx) -> Status {
        ctx.commands().destroy(EntityHandle{});
        return {};
    });
    expectHalt(ErrorCode::Cycle, "commands.planner[0].parent", [](Fixture& f, StepContext& ctx) -> Status {
        ctx.commands().setParent(f.parent, f.child);
        return {};
    });
    expectHalt(ErrorCode::Cycle, "commands.planner[3].parent", [](Fixture&, StepContext& ctx) -> Status {
        auto a = ctx.commands().spawn(), b = ctx.commands().spawn();
        ctx.commands().setParent(a, b);
        ctx.commands().setParent(b, a);
        return {};
    });
    expectHalt(ErrorCode::DuplicateComponent, "commands.planner[0].game.Health", [](Fixture& f, StepContext& ctx) -> Status {
        ctx.commands().add(f.parent, Health{});
        return {};
    });
    expectHalt(ErrorCode::DuplicateComponent, "commands.planner[1].game.Health", [](Fixture& f, StepContext& ctx) -> Status {
        ctx.commands().add(f.child, Health{});
        ctx.commands().add(f.child, Health{});
        return {};
    });
    expectHalt(ErrorCode::MissingComponent, "commands.planner[0].game.Health", [](Fixture& f, StepContext& ctx) -> Status {
        ctx.commands().remove<Health>(f.child);
        return {};
    });
    expectHalt(ErrorCode::MissingComponent, "commands.planner[0].component", [](Fixture& f, StepContext& ctx) -> Status {
        ctx.commands().add(f.child, Velocity{});
        return {};
    });
    expectHalt(ErrorCode::InvalidValue, "commands.planner[0].core.Transform", [](Fixture& f, StepContext& ctx) -> Status {
        ctx.commands().setTransform(f.child, Transform{{NAN, 0, 0}});
        return {};
    });
    expectHalt(ErrorCode::Undeclared, "systems.planner.game.Health", [](Fixture& f, StepContext& ctx) -> Status {
        if (auto* health = ctx.write<Health>(f.parent)) health->value = 0;
        return {};
    });
    expectHalt(ErrorCode::Locked, "systems.planner.add", [](Fixture& f, StepContext& ctx) -> Status {
        return ctx.setTransform(f.parent, {});  // Adding a transform is structural.
    }, {"core.Transform"});
    expectHalt(ErrorCode::Unknown, "systems.planner", [](Fixture&, StepContext&) -> Status {
        throw std::runtime_error("boom");
    });
    expectHalt(ErrorCode::StaleHandle, "commands.planner[2].target", [](Fixture& f, StepContext& ctx) -> Status {
        ctx.commands().remove<Health>(f.parent);
        ctx.commands().destroy(f.parent);
        ctx.commands().add(f.child, Health{});
        return {};
    });

    // Tokens die with their commit group.
    Pending saved{};
    Fixture reuse([&](Fixture&, StepContext& ctx) -> Status {
        if (ctx.tick().value == 0) saved = ctx.commands().spawn();
        else ctx.commands().destroy(saved);
        return {};
    });
    CHECK(value(reuse.simulation.step()).spawned.size() == 1 && reuse.world.size() == 3);
    const auto stepped = reuse.simulation.step();
    const auto* error = failure(stepped);
    CHECK(error && error->code == ErrorCode::StaleHandle && error->path == "commands.planner[0].target");
    CHECK(error->message.find("commit group") != std::string::npos && reuse.world.size() == 3);
}

void grouped() {
    World world;
    CHECK(!world.registerComponent<Health>("game.Health"));
    const auto anchor = value(world.create());
    Simulation simulation(world);
    std::optional<Pending> shared;
    CHECK(!start(simulation, {
        sys("maker", Phase::PreGame, {}, {}, [&](StepContext& ctx) -> Status {
            if (ctx.tick().value) return {};
            auto a = ctx.commands().spawn(), b = ctx.commands().spawn();
            ctx.commands().add(a, Health{5});
            ctx.commands().setTransform(a, {{1, 2, 3}});
            ctx.commands().setParent(b, a);
            ctx.commands().destroy(b);
            shared = a;
            return {};
        }),
        sys("linker", Phase::PostGame, {}, {}, [&](StepContext& ctx) -> Status {
            if (shared && !ctx.tick().value) ctx.commands().setParent(*shared, anchor);
            return {};
        }),
        sys("publisher", Phase::Publish, {"game.Health"}, {}, [&](StepContext& ctx) -> Status {
            if (ctx.tick().value == 2) ctx.commands().spawn();
            return {};
        }),
    }));
    const auto report = value(simulation.step());
    CHECK(report.commands == 7 && report.spawned.size() == 2);
    const auto a = report.spawned[0], b = report.spawned[1];
    CHECK(world.alive(a) && !world.alive(b) && world.size() == 2);
    CHECK(world.find<Health>(a)->value == 5 && world.parent(a) == anchor);
    CHECK(std::get<Affine>(world.worldTransform(a)).origin == Vec3{1, 2, 3});
    CHECK(value(simulation.step()).commands == 0);
    const auto stepped = simulation.step();
    const auto* error = failure(stepped);
    CHECK(error && error->code == ErrorCode::Locked && error->path == "systems.publisher.commands");
}

void events() {
    World world;
    Simulation simulation(world);
    CHECK(!simulation.registerEvent<Ping>("game.Ping"));
    std::vector<std::pair<std::uint64_t, int>> seen;
    CHECK(!start(simulation, {
        sys("emitter", Phase::PreGame, {}, {"game.Ping"}, [](StepContext& ctx) -> Status {
            return ctx.emit(Ping{int(ctx.tick().value)});
        }),
        sys("reader", Phase::PostGame, {"game.Ping"}, {}, [&](StepContext& ctx) -> Status {
            if (ctx.tick().value % 2) return {};
            for (const auto& ping : ctx.events<Ping>()) seen.emplace_back(ctx.tick().value, ping.n);
            return {};
        }),
        sys("intruder", Phase::Publish, {}, {}, [](StepContext& ctx) -> Status {
            if (ctx.tick().value == 5) return ctx.emit(Ping{});
            return {};
        }),
    }));
    std::vector<std::size_t> expired;
    for (int i = 0; i < 5; ++i) {
        const auto report = value(simulation.step());
        expired.push_back(report.expired.empty() ? 0 : report.expired[0].second);
        CHECK(report.expired.empty() || report.expired[0].first == "game.Ping");
    }
    // Tick 0 sees nothing from its own emitter. Odd ticks skip reading, so their events expire.
    CHECK(seen == (std::vector<std::pair<std::uint64_t, int>>{{2, 1}, {4, 3}}));
    CHECK(expired == (std::vector<std::size_t>{0, 0, 1, 0, 1}));
    const auto stepped = simulation.step();
    const auto* error = failure(stepped);
    CHECK(error && error->code == ErrorCode::Undeclared && error->path == "systems.intruder.game.Ping");
}
}

void streams() {
    auto noop = [](StepContext&) -> Status { return {}; };
    for (int variant = 0; variant < 3; ++variant) {
        World world;
        Simulation simulation(world);
        CHECK(!simulation.registerStream<Ping>("game.Beep"));
        std::vector<System> systems{sys("w", variant == 0 ? Phase::PostGame : Phase::PreGame, {}, {"game.Beep"}, noop),
                                    sys("r", Phase::PreGame, {"game.Beep"}, {}, noop, variant == 2 ? std::vector<std::string>{"w"} : std::vector<std::string>{})};
        const auto error = start(simulation, systems);
        if (variant == 2) CHECK(!error);
        else CHECK(code(error) == ErrorCode::Conflict && error->path == "systems.r");
    }
    World world;
    Simulation simulation(world);
    CHECK(!simulation.registerStream<Ping>("game.Beep"));
    std::vector<std::pair<std::uint64_t, int>> seen;
    CHECK(!start(simulation, {
        sys("writer", Phase::PreGame, {}, {"game.Beep"}, [](StepContext& ctx) -> Status {
            if (ctx.tick().value == 1) return {};
            return ctx.emit(Ping{int(ctx.tick().value) * 10});
        }),
        sys("reader", Phase::PostGame, {"game.Beep"}, {}, [&](StepContext& ctx) -> Status {
            for (const auto& ping : ctx.events<Ping>()) seen.emplace_back(ctx.tick().value, ping.n);
            return {};
        }),
    }));
    for (int i = 0; i < 3; ++i) {
        const auto report = value(simulation.step());
        CHECK(report.expired.empty());
        const auto host = simulation.read<Ping>();
        CHECK(host.size() == (i == 1 ? 0u : 1u) && (host.empty() || host[0].n == i * 10));
    }
    CHECK(seen == (std::vector<std::pair<std::uint64_t, int>>{{0, 0}, {2, 20}}));
    CHECK(simulation.read<Score>().empty());
}

// "name?" is for a system that may not be there: it orders those that are, and is no mistake otherwise.
void optionalOrder() {
    World world;
    Simulation simulation(world);
    std::vector<std::string> ran;
    auto named = [&](std::string name, std::vector<std::string> after = {}) {
        return sys(name, Phase::PreGame, {}, {}, [&ran, name](StepContext&) -> Status { return ran.push_back(name), Status{}; }, std::move(after));
    };
    CHECK(!start(simulation, {named("a", {"b?", "ghost?"}), named("b")}));
    value(simulation.step());
    CHECK(ran == (std::vector<std::string>{"b", "a"}));
    CHECK(code(simulation.replaceSystems({"a"}, {named("a", {"ghost"})})) == ErrorCode::InvalidValue);
}

void replacing() {
    World world;
    const auto signal = std::get<std::uint32_t>(world.registerRecord("game.Signal", 2));
    Simulation simulation(world);
    std::vector<std::string> ran;
    auto named = [&](std::string name, std::vector<std::string> after = {}) {
        return sys(name, Phase::PreGame, {}, {}, [&ran, name](StepContext&) -> Status {
            ran.push_back(name);
            return {};
        }, std::move(after));
    };
    CHECK(!start(simulation, {named("a"), named("b"), sys("spawner", Phase::PostGame, {}, {}, [&](StepContext& ctx) -> Status {
        if (ctx.tick().value == 0) {
            auto t = ctx.commands().spawn();
            ctx.commands().addRecord(t, signal, {12, 0});
        }
        if (ctx.tick().value == 1) ctx.commands().addRecord(ctx.commands().spawn(), signal, {1});
        return {};
    })}));
    const auto first = value(simulation.step());
    CHECK(ran == (std::vector<std::string>{"a", "b"}) && world.record(signal, first.spawned[0])[0] == 12);
    // A cycle in the replacement is rejected and the old schedule keeps running.
    const auto error = simulation.replaceSystems({"a"}, {named("c", {"b"}), named("b2", {"c"})});
    CHECK(!error);
    CHECK(code(simulation.replaceSystems({}, {named("c")})) == ErrorCode::Conflict);  // Duplicate name.
    CHECK(code(simulation.replaceSystems({"c"}, {named("c", {"b2"})})) == ErrorCode::Cycle);
    CHECK(code(simulation.replaceSystems({"ghost"}, {})) == ErrorCode::InvalidValue);
    CHECK(code(simulation.checkReplace({}, {sys("r", Phase::PreGame, {"game.Later"}, {}, [](StepContext&) -> Status { return {}; })})) ==
          ErrorCode::MissingComponent);
    CHECK(!simulation.checkReplace({}, {sys("r", Phase::PreGame, {"game.Later"}, {}, [](StepContext&) -> Status { return {}; })},
                                   [](std::string_view name) { return name == "game.Later"; }));
    ran.clear();
    const auto stepped = simulation.step();
    // Record values are checked against the stride as part of the whole commit group.
    const auto* failed = failure(stepped);
    CHECK(ran == (std::vector<std::string>{"b", "c", "b2"}));
    CHECK(failed && failed->code == ErrorCode::InvalidValue && failed->path == "commands.spawner[1].game.Signal");
    // Systems cannot be swapped from inside a step.
    World other;
    Simulation inner(other);
    Status nested;
    CHECK(!start(inner, {sys("self", Phase::PreGame, {}, {}, [&](StepContext&) -> Status {
        nested = inner.replaceSystems({"self"}, {});
        return {};
    })}));
    value(inner.step());
    CHECK(code(nested) == ErrorCode::Locked);
}

void realMain() {
    clocks();
    actions();
    scheduling();
    replay();
    commits();
    grouped();
    events();
    streams();
    replacing();
    optionalOrder();
}

#include <iostream>
int main() {
    try {
        realMain();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
