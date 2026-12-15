// R09: seeded random streams, state digests, replay recordings, first-difference search, run
// comparison down to the system and field, and origins linking runtime entities to their source.
#include <haniya/world/Replay.hpp>
#include <haniya/base/Version.hpp>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

using namespace haniya::world;
using haniya::base::Hasher;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
template<class T> T value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
void ok(const Status& status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}

struct Walker {
    float x{};
    int steps{};
};
void hashValue(Hasher& h, const Walker& w) noexcept { h.f32(w.x).i64(w.steps); }
struct Note {  // No hashValue: compared by count only.
    std::string text;
};

// A small game: walkers move by random amounts, the "spawn" action adds one, and a record keeps a
// running score. Candidates change one thing to show how differences are found.
struct Game {
    enum class Variant { Original, ScoreBug, ExtraSystem, Renamed };
    World world;
    Simulation simulation;
    std::uint32_t score{};
    EntityHandle first;

    explicit Game(Variant variant = Variant::Original, float dt = 1.f / 60.f) : simulation(world, dt) {
        ok(world.registerComponent<Walker>("game.Walker"));
        ok(world.registerComponent<Note>("game.Note"));
        ok(installOrigins(world));
        score = value(world.registerRecord("game.Score", 2));
        first = value(world.create());
        ok(world.add(first, Walker{}));
        ok(world.add(first, Note{"first"}));
        ok(world.add(first, Origin{"scene-1", "obj-1", "", "", "", "", {}}));
        ok(world.addRecord(score, first, std::vector<double>{0, 0}));
        ok(simulation.addSystem({variant == Variant::Renamed ? "game.stroll" : "game.walk", Phase::PreGame, {}, {"game.Walker"}, {}, {},
                                 [](StepContext& ctx) {
                                     return ctx.each<Walker>([&](EntityHandle, Walker& w) {
                                         w.x += float(ctx.random().uniform());
                                         ++w.steps;
                                     });
                                 }}));
        ok(simulation.addSystem({"game.spawn", Phase::PostGame, {}, {"game.Walker", "core.Origin"}, {}, {}, [](StepContext& ctx) -> Status {
                                     if (!ctx.actions().pressed("spawn")) return {};
                                     const auto token = ctx.commands().spawn();
                                     ctx.commands().add(token, Walker{});
                                     ctx.commands().add(token, Origin{"", "", "", "game", ctx.system(), "game.cpp:61", ctx.tick()});
                                     return {};
                                 }}));
        const auto type = score;
        ok(simulation.addSystem({"game.score", Phase::PostGame, {"game.Walker"}, {"game.Score"}, {"game.spawn"}, {},
                                 [type, variant](StepContext& ctx) -> Status {
                                     std::vector<EntityHandle> walkers;
                                     const std::uint32_t types[]{type};
                                     const char writes[]{1};
                                     if (auto error = ctx.join(types, writes, walkers)) return error;
                                     for (const auto h : walkers) {
                                         auto* row = ctx.writeRecord(type, h);
                                         row[0] += ctx.read<Walker>(h)->x;
                                         row[1] = double(ctx.tick().value);
                                         if (variant == Variant::ScoreBug && ctx.tick().value >= 40) row[0] += 1;
                                     }
                                     return {};
                                 }}));
        if (variant == Variant::ExtraSystem)
            ok(simulation.addSystem({"game.noise", Phase::PreGame, {}, {}, {}, {}, [](StepContext& ctx) -> Status {
                                         ctx.random().next();
                                         return {};
                                     }}));
        ok(simulation.seed(7));
        ok(simulation.start());
    }
    void run(std::uint64_t ticks, Recorder* recorder = nullptr) {
        for (std::uint64_t i = 0; i < ticks; ++i) {
            value(simulation.step());
            if (recorder) recorder->capture();
        }
    }
};

std::string field(std::string_view component, std::size_t index) {
    if (component == "game.Score") return index == 0 ? "game.Score.total" : "game.Score.tick";
    return {};
}

void randoms() {
    Random a(1, "a"), b(1, "a"), c(1, "b"), d(2, "a");
    bool differ = false;
    for (int i = 0; i < 100; ++i) {
        const auto x = a.next();
        CHECK(x == b.next());
        differ |= x != c.next() || x != d.next();
    }
    CHECK(differ && a == b && a.draws() == 100);
    std::set<std::int64_t> seen;
    for (int i = 0; i < 2000; ++i) {
        const auto v = a.range(-3, 3);
        CHECK(v >= -3 && v <= 3);
        seen.insert(v);
        const auto u = a.uniform();
        CHECK(u >= 0 && u < 1);
    }
    CHECK(seen.size() == 7);
    a.range(INT64_MIN, INT64_MAX);  // The full range takes the 64-bit path.

    // Adding a system does not shift the numbers another system draws.
    Game plain, extra(Game::Variant::ExtraSystem);
    plain.run(5);
    extra.run(5);
    CHECK(plain.simulation.randoms().at("game.walk") == extra.simulation.randoms().at("game.walk"));
    CHECK(extra.simulation.randoms().contains("game.noise") && !plain.simulation.randoms().contains("game.noise"));
    const auto late = plain.simulation.seed(9);
    CHECK(late && late->code == ErrorCode::Locked);
}

void digests() {
    Game a, b;
    a.run(10);
    b.run(10);
    const auto da = digest(a.simulation), db = digest(b.simulation);
    CHECK(da.total == db.total && da.tick.value == 9 && compare(da, db).empty());
    CHECK(da.part("game.Note") && !da.part("game.Note")->compared && da.part("game.Note")->count == 1);
    CHECK(da.part("random:game.walk") && da.part("random:game.walk")->count == 20);
    CHECK(da.part("entities")->count == 1 && da.part("core.Origin")->compared);
    // Unhashed values do not count; hashed ones do, and -0 equals 0.
    b.world.find<Note>(b.first)->text = "changed";
    CHECK(digest(b.simulation).total == da.total);
    b.world.find<Walker>(b.first)->x += 1;
    const auto changed = compare(da, digest(b.simulation));
    CHECK(changed.size() == 1 && changed[0].name == "game.Walker" && changed[0].expected->count == 1);
    const auto found = differences(a.world, b.world, "game.Walker");
    CHECK(found.size() == 1 && found[0].entity.slot == b.first.slot && found[0].expected && found[0].actual);
    Hasher zero, negative;
    zero.f64(0.0);
    negative.f64(-0.0);
    CHECK(zero.value() == negative.value());
    Hasher nan1, nan2;
    nan1.f64(std::nan("1"));
    nan2.f64(-std::nan("2"));
    CHECK(nan1.value() == nan2.value());
    Hasher ab, c;
    ab.text("ab").text("c");
    c.text("a").text("bc");
    CHECK(ab.value() != c.value());
    // The tree is part of the state.
    Game p, q;
    const auto child = value(p.world.create()), other = value(q.world.create());
    ok(p.world.setParent(child, p.first));
    CHECK(child.slot == other.slot);
    const auto tree = differences(p.world, q.world, "entities");
    CHECK(tree.size() == 1 && tree[0].entity.slot == child.slot);
    CHECK(compare(digest(p.world), digest(q.world)).size() == 1);
}

Recording record(Game& game, std::uint64_t ticks, std::uint64_t every = 1) {
    ok(game.simulation.actions().queue(Tick{10}, "spawn", 1));
    ok(game.simulation.actions().queue(Tick{11}, "spawn", 0));
    ok(game.simulation.actions().queue(Tick{30}, "spawn", 1));
    Recorder recorder(game.simulation, every);
    game.run(ticks, &recorder);
    return recorder.finish({{"module", "game", "v1"}, {"asset", "walker.glb", "aa"}});
}

void recordings() {
    Game game;
    const auto r = record(game, 60, 10);
    CHECK(r.ticks == 60 && r.digests.size() == 7 && r.digests[5].tick.value == 50 && r.digests.back().tick.value == 59 && r.inputs.size() == 3);
    CHECK(r.seed == 7 && r.contract == haniya::base::contractVersion() && r.systems == game.simulation.order());
    const auto text = encode(r);
    const auto back = value(decode(text));
    CHECK(encode(back) == text && back.digests[3].parts == r.digests[3].parts && back.inputs == r.inputs);
    auto copy = r;
    copy.bindings.push_back({"asset", "Roads/main street.glb", ""});
    std::sort(copy.bindings.begin(), copy.bindings.end());
    CHECK(value(decode(encode(copy))).bindings == copy.bindings);
    auto bad = [](std::string_view input, std::string_view where, std::string_view message) {
        const auto result = decode(input);
        const auto* error = std::get_if<Error>(&result);
        if (!error || error->path != where || error->message.find(message) == std::string::npos)
            throw std::runtime_error("decode of '" + std::string(input) + "' gave " + (error ? error->path + ": " + error->message : "success"));
    };
    bad("haniya-replay 2\n", "replay:1", "expected 'haniya-replay 1'");
    bad("haniya-replay 1\ndt 0\n", "replay:2", "dt: expected a positive number");
    bad("haniya-replay 1\nsystem a%G1\n", "replay:2", "bad escape");
    bad("haniya-replay 1\ndigest 4 00ff 2\npart entities 1 -\n", "replay:3", "recording ends inside a digest");
    bad("haniya-replay 1\ndigest 4 00ff 1\ninput 1 jump 1\n", "replay:3", "digest expects 1 more part lines");
    bad("haniya-replay 1\ninput 5 a 1\ninput 4 a 0\n", "replay:3", "ticks must not decrease");
    bad("haniya-replay 1\nwobble\n", "replay:2", "unknown or malformed line 'wobble'");
    bad("", "replay:0", "empty recording");
}

void replays() {
    Recording r;
    {
        Game game;
        r = record(game, 120);
        CHECK(game.world.size() == 3);
    }
    {
        Game again;
        const auto report = value(replay(r, again.simulation, [] {
            return std::vector<Binding>{{"asset", "walker.glb", "aa"}, {"module", "game", "v1"}};
        }));
        CHECK(report.matches() && !report.rebound() && report.compared == 120 && again.world.size() == 3);
    }
    {
        Game decoded;
        CHECK(value(replay(value(decode(encode(r))), decoded.simulation)).matches());
    }
    {
        // A changed module, a missing asset and a candidate that diverges at tick 40.
        Game candidate(Game::Variant::ScoreBug);
        const auto report = value(replay(r, candidate.simulation, [] { return std::vector<Binding>{{"module", "game", "v2"}}; }));
        CHECK(report.rebound() && report.divergedAt && report.divergedAt->value == 40 && report.compared == 41);
        CHECK(report.parts.size() == 1 && report.parts[0].name == "game.Score");
        CHECK(report.mismatches.size() == 2);
        CHECK(report.mismatches[0].what == "asset" && report.mismatches[0].name == "walker.glb" && report.mismatches[0].current.empty());
        CHECK(report.mismatches[1].what == "module" && report.mismatches[1].recorded == "v1" && report.mismatches[1].current == "v2");
    }
    {
        // A different step and an extra system are reported before any state.
        Game slow(Game::Variant::ExtraSystem, 1.f / 30.f);
        const auto report = value(replay(r, slow.simulation));
        CHECK(report.mismatches.size() == 2 && report.mismatches[0].what == "dt" && report.mismatches[1].what == "system");
        CHECK(report.mismatches[1].name == "pregame/game.noise" && report.mismatches[1].recorded.empty());
        CHECK(report.divergedAt && report.divergedAt->value == 0);
    }
    {
        Game stepped;
        stepped.run(1);
        const auto result = replay(r, stepped.simulation);
        CHECK(std::holds_alternative<Error>(result) && std::get<Error>(result).code == ErrorCode::Locked);
    }
}

// A host change between steps (here a teleport standing in for a module reload) is recorded with
// its tick and repeated by the replay handler.
void changes() {
    auto teleport = [](Game& game, float x) -> Binding {
        game.world.find<Walker>(game.first)->x = x;
        return {"edit", "teleport", std::to_string(int(x))};
    };
    Recording r;
    {
        Game game;
        Recorder recorder(game.simulation);
        game.run(20, &recorder);
        recorder.change(teleport(game, 100));
        game.run(20, &recorder);
        r = recorder.finish({});
        CHECK(r.changes.size() == 1 && r.changes[0].tick.value == 20 && value(decode(encode(r))).changes == r.changes);
    }
    {
        Game again;
        const auto report = value(replay(r, again.simulation, {}, [&](const Change& c) -> Result<Binding> {
            CHECK(c.tick == again.simulation.tick());
            return teleport(again, 100);
        }));
        CHECK(report.matches() && !report.rebound() && report.compared == 40);
    }
    {
        Game other;
        const auto report = value(replay(r, other.simulation, {}, [&](const Change&) -> Result<Binding> { return teleport(other, 50); }));
        CHECK(report.rebound() && report.mismatches[0].what == "change" && report.mismatches[0].name == "teleport@20");
        CHECK(report.mismatches[0].recorded == "100" && report.mismatches[0].current == "50" && report.divergedAt->value == 20);
    }
    {
        Game failing;
        const auto report = value(replay(r, failing.simulation, {}, [](const Change&) -> Result<Binding> {
            return Error{ErrorCode::Script, "reload", "syntax error"};
        }));
        CHECK(report.error && report.error->path == "replay.changes.teleport" && report.compared == 20);
    }
    Game missing;
    const auto refused = replay(r, missing.simulation);
    CHECK(std::holds_alternative<Error>(refused) && std::get<Error>(refused).path == "replay.changes");
}

void comparing() {
    const std::vector<ActionInput> inputs{{Tick{10}, "spawn", 1}, {Tick{11}, "spawn", 0}};
    {
        Game a, b;
        CHECK(!value(compareRuns(a.simulation, b.simulation, inputs, 60)));
    }
    {
        Game a, b(Game::Variant::ScoreBug);
        const auto d = value(compareRuns(a.simulation, b.simulation, inputs, 60, field));
        CHECK(d && d->tick.value == 40 && d->system == "game.score");
        CHECK(d->parts.size() == 1 && d->parts[0].name == "game.Score");
        CHECK(d->entities.size() == 1 && d->entities[0].entity.slot == a.first.slot);
        CHECK(d->entities[0].fields.size() == 1 && d->entities[0].fields[0].field == "game.Score.total");
        CHECK(std::abs(d->entities[0].fields[0].actual - d->entities[0].fields[0].expected - 1) < 1e-9);
    }
    {
        Game a, b(Game::Variant::Renamed);
        const auto d = value(compareRuns(a.simulation, b.simulation, inputs, 60));
        CHECK(d && d->tick.value == 0 && d->system == "systems");
    }
}

void origins() {
    Game game;
    const auto placed = value(game.world.create());
    ok(game.world.add(placed, Origin{"scene-1", "obj-1", "B17/east", "", "", "", {}}));
    ok(game.simulation.actions().queue(Tick{3}, "spawn", 1));
    game.run(5);
    CHECK((instancesOf(game.world, "obj-1") == std::vector<EntityHandle>{game.first, placed}));
    CHECK((instancesOf(game.world, "obj-1", "B17/east") == std::vector<EntityHandle>{placed}));
    CHECK(instancesOf(game.world, "obj-2").empty());
    std::optional<EntityHandle> spawned;
    for (std::uint32_t slot = 0; slot < game.world.slotCount(); ++slot)
        if (auto h = game.world.live(slot); h && *h != game.first && *h != placed) spawned = h;
    CHECK(spawned);
    const auto* o = originOf(game.world, *spawned);
    CHECK(o && o->system == "game.spawn" && o->tick.value == 3 && o->object.empty() && o->location == "game.cpp:61");
    CHECK(originOf(game.world, game.first)->scene == "scene-1");
    World bare;
    CHECK(instancesOf(bare, "obj-1").empty());
}
}

int main() try {
    randoms();
    digests();
    recordings();
    replays();
    changes();
    comparing();
    origins();
    std::cout << "digest tests passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
