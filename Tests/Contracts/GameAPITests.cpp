// Game modules in Lua: components and systems without C++ changes, batch columns, diagnostics,
// budgets and hot reload that keeps the old version on any failure.
#include <haniya/gameapi/Modules.hpp>
#include <haniya/world/Replay.hpp>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace haniya::gameapi;
using haniya::world::Phase;
using haniya::world::StepContext;
using haniya::world::Transform;
using haniya::world::World;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
template<class T> T value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
void ok(const Status& status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}
bool contains(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

const char* traffic = R"(-- Signals cycle through their period. Spawning happens on the "spawn" action.
local cycles = 0
return {
    name = "traffic",
    version = 1,
    register = function(api)
        api.component("traffic.Signal", {
            period = api.number{default = 12, min = 0.1},
            phase = api.number{},
            green = api.boolean{default = true},
        })
        api.system{
            name = "traffic.cycle", phase = "pregame",
            reads = {}, writes = {"traffic.Signal"},
            run = function(ctx)
                cycles = cycles + 1
                local n = ctx:query({"traffic.Signal"}, function(b)
                    local s = b.Signal
                    for i = 1, b.n do
                        s.phase[i] = (s.phase[i] + ctx.dt) % s.period[i]
                        s.green[i] = s.phase[i] < s.period[i] / 2
                    end
                end)
                ctx:metric("signals", n)
                ctx:metric("cycles", cycles)
            end,
        }
        api.system{
            name = "traffic.spawn", phase = "postgame",
            run = function(ctx)
                local count = ctx:action("spawn")
                for i = 1, count do
                    ctx:spawn{["traffic.Signal"] = {period = 4 + i}, ["core.Transform"] = {position = {i, 0, 0}}}
                end
            end,
        }
    end,
    save = function() return {cycles = cycles} end,
    restore = function(state) cycles = state.cycles end,
}
)";

struct Game {
    World world;
    Simulation simulation{world};
    std::unique_ptr<Modules> modules;

    explicit Game(std::vector<Source> sources, Budget budget = {}) {
        modules = value(Modules::load(simulation, std::move(sources), budget));
        ok(simulation.start());
    }
    // Actions hold their value until changed, so the press is released on the next tick.
    void spawn(int n) {
        ok(simulation.actions().queue(simulation.tick(), "spawn", float(n)));
        ok(simulation.actions().queue(haniya::world::Tick{simulation.tick().value + 1}, "spawn", 0));
    }
    haniya::world::StepReport step() { return value(simulation.step()); }
    std::uint32_t type(const char* name) { return *world.typeNamed(name); }
    const double* row(const char* name, EntityHandle h) { return std::as_const(world).record(type(name), h); }
};

Source source(std::string name, std::string text) { return {name, "Modules/" + name + ".lua", std::move(text)}; }

std::string replace(std::string text, std::string_view from, std::string_view to) {
    const auto at = text.find(from);
    if (at == std::string::npos) throw std::runtime_error("fixture text not found: " + std::string(from));
    return text.replace(at, from.size(), to);
}

void basics() {
    Game game({source("traffic", traffic)});
    game.spawn(2);
    const auto first = game.step();
    CHECK(first.spawned.size() == 2 && game.world.size() == 2);
    const auto a = first.spawned[0];
    CHECK(game.row("traffic.Signal", a)[1] == 5);  // Fields sort as green, period, phase.
    CHECK(std::get<haniya::world::Affine>(game.world.worldTransform(a)).origin == haniya::world::Vec3{1, 0, 0});
    for (int i = 0; i < 30; ++i) game.step();
    const auto* signal = game.row("traffic.Signal", a);
    CHECK(std::abs(signal[2] - std::fmod(30.0 / 60, 5)) < 1e-6 && signal[0] == 1);
    CHECK(game.modules->metrics().at("signals") == 2 && game.modules->metrics().at("cycles") == 31);
    const auto description = game.modules->describe();
    CHECK(contains(description, "\"traffic.Signal\"") && contains(description, "\"min\": 0.1") &&
          contains(description, "\"traffic.cycle\"") && contains(description, "ctx:query"));
    const auto* component = game.modules->component("traffic.Signal");
    CHECK(component && component->stride == 3 && component->fields[1].fallback[0] == 12);
}

void batches() {
    // 10 000 signals are written through one query per tick.
    Budget budget;
    budget.commands = 40'000;
    Game game({source("traffic", traffic)}, budget);
    game.spawn(10'000);
    game.step();
    CHECK(game.world.size() == 10'000);
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) game.step();
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 20;
    std::cout << "lua batch write of 10000 records: " << ms << " ms per tick\n";
    CHECK(game.modules->metrics().at("signals") == 10'000);
}

void diagnostics() {
    auto bad = [](std::string_view from, std::string_view to) {
        Game game({source("traffic", replace(traffic, from, to))});
        game.spawn(1);
        auto result = game.simulation.step();
        if (!std::holds_alternative<Error>(result)) result = game.simulation.step();
        CHECK(std::holds_alternative<Error>(result));
        return std::get<Error>(result);
    };
    // A bad value is reported where the batch was requested, naming the field and entity.
    auto error = bad("s.green[i] = s.phase[i] < s.period[i] / 2", "s.phase[i] = 'soon'");
    CHECK(error.code == ErrorCode::Script && error.path == "systems.traffic.cycle");
    CHECK(contains(error.message, "Modules/traffic.lua:17:") && contains(error.message, "traffic.Signal.phase of entity slot 0: expected a number, got string"));
    error = bad("s.green[i] = s.phase[i] < s.period[i] / 2", "s.period[i] = -1");
    CHECK(contains(error.message, "is below the minimum 0.1"));
    error = bad("reads = {}, writes = {\"traffic.Signal\"}", "reads = {\"traffic.Signal\"}, writes = {}");
    CHECK(contains(error.message, "declares only reads for traffic.Signal but changed traffic.Signal.phase of entity slot 0"));
    error = bad("{period = 4 + i}", "{period = 4 + i, colour = 1}");
    CHECK(contains(error.message, "traffic.Signal has no field colour") && error.path == "systems.traffic.spawn");
    // The sandbox has no loaders, files, OS access or randomness.
    error = bad("cycles = cycles + 1", "cycles = cycles + #tostring(io) + load('x')");
    CHECK(error.code == ErrorCode::Script && contains(error.message, "attempt to call a nil value (global 'load')"));
    error = bad("cycles = cycles + 1", "cycles = math.random()");
    CHECK(contains(error.message, "field 'random'"));
    error = bad("cycles = cycles + 1", "while true do end");
    CHECK(error.code == ErrorCode::Exhausted && contains(error.message, "instruction budget"));
}

std::string loadError(std::vector<Source> sources, Budget budget = {}) {
    World world;
    Simulation simulation(world);
    auto result = Modules::load(simulation, std::move(sources), budget);
    if (auto* error = std::get_if<Error>(&result)) return std::string(haniya::base::codeName(error->code)) + " " + error->path + ": " + error->message;
    return {};
}

void loading() {
    CHECK(contains(loadError({source("traffic", "return {name = 'traffic', register = function(api) api.component('Signal', {x = api.number()}) end}")}),
                   "must be named traffic.Name"));
    CHECK(contains(loadError({source("traffic", "return {name = 'traffic', register = function(api) api.component('traffic.S', {x = api.text()}) end}")}),
                   "attempt to call a nil value (field 'text')"));
    CHECK(contains(loadError({source("traffic", "return {name = 'traffic', register = function(api) api.component('traffic.S', {x = api.number{default = 1, min = 2}}) end}")}),
                   "is below the minimum 2"));
    CHECK(contains(loadError({source("traffic", "return {name = 'other', register = function() end}")}), "module table name must be 'traffic'"));
    CHECK(contains(loadError({source("traffic", "return {name = 'traffic', register = function() end")}), "script.error Modules/traffic.lua: Modules/traffic.lua:1:"));
    CHECK(contains(loadError({source("a", "return {name = 'a', requires = {'b'}, register = function() end}"),
                              source("b", "return {name = 'b', requires = {'a'}, register = function() end}")}),
                   "graph.cycle Modules/a.lua: module dependency cycle: a -> b -> a"));
    CHECK(contains(loadError({source("a", "return {name = 'a', requires = {'ghost'}, register = function() end}")}), "requires unknown module ghost"));
    Budget small;
    small.memory = 1u << 20;
    CHECK(contains(loadError({source("a", "return {name = 'a', register = function() local t = {} for i = 1, 1e7 do t[i] = i end end}")}, small),
                   "counter.exhausted Modules/a.lua: memory budget"));
    CHECK(contains(loadError({source("a", "return {name = 'a', register = function(api) api.system{name = 'a.s', reads = {'b.Missing'}, run = function() end} end}")}),
                   "unknown component or event b.Missing"));
}

void reloading() {
    Game game({source("traffic", traffic)});
    game.spawn(1);
    const auto a = game.step().spawned[0];
    for (int i = 0; i < 9; ++i) game.step();
    const double phase = game.row("traffic.Signal", a)[2];
    auto expectKept = [&](std::string text, std::string_view expected, std::vector<Source> extra = {}) {
        extra.insert(extra.begin(), source("traffic", std::move(text)));
        const auto error = game.modules->reload(std::move(extra));
        if (!error || !contains(error->message, expected))
            throw std::runtime_error("expected reload failure containing '" + std::string(expected) + "', got " +
                                     (error ? error->message : "success"));
        // The old version keeps running unchanged.
        const auto before = game.modules->metrics().at("cycles");
        game.step();
        CHECK(game.modules->metrics().at("cycles") == before + 1 && game.modules->reloads() == 0);
    };
    expectKept(replace(traffic, "local cycles = 0", "local cycles = = 0"), "Modules/traffic.lua:2:");
    expectKept(replace(traffic, "restore = function(state) cycles = state.cycles end", "restore = function(state) error('bad state') end"), "bad state");
    expectKept(replace(traffic, "restore = function(state) cycles = state.cycles end,", ""), "has no restore");
    expectKept(replace(traffic, "green = api.boolean{default = true}", "green = api.number{}"), "field changed from boolean to number");
    expectKept(replace(traffic, "register = function(api)", "register = function(api) while true do end"), "instruction budget");
    expectKept(replace(traffic, "version = 1,", "version = 1, requires = {'roads'},"), "module dependency cycle",
               {source("roads", "return {name = 'roads', requires = {'traffic'}, register = function() end}")});
    expectKept(replace(traffic, "reads = {}, writes = {\"traffic.Signal\"}", "reads = {}, writes = {\"traffic.Signal\"}, after = {\"traffic.spawn\"}"),
               "contradicts phases");

    // A successful reload migrates records, keeps module state and swaps systems at the tick boundary.
    std::string next = replace(traffic, "version = 1,", "version = 2,");
    next = replace(next, "phase = api.number{},", "phase = api.number{},\n            offset = api.number{default = 0.5},");
    next = replace(next, "s.green[i] = s.phase[i] < s.period[i] / 2", "s.green[i] = s.phase[i] + s.offset[i] < s.period[i] / 2");
    next = replace(next, "restore = function(state) cycles = state.cycles end", "restore = function(state, from) cycles = state.cycles + 1000 * from end");
    const auto cycles = game.modules->metrics().at("cycles");
    const double before = game.row("traffic.Signal", a)[3 - 1 + 0];
    ok(game.modules->reload({source("traffic", next)}));
    CHECK(game.modules->reloads() == 1 && game.modules->component("traffic.Signal")->stride == 4);
    const auto* row = game.row("traffic.Signal", a);  // green, offset, period, phase
    CHECK(row[1] == 0.5 && row[2] == 5 && row[3] == before && before != phase);
    game.step();
    CHECK(game.modules->metrics().at("cycles") == cycles + 1000 + 1);
    CHECK(contains(game.modules->describe(), "\"offset\""));
}

void determinism() {
    auto run = [] {
        Game game({source("traffic", traffic)});
        std::vector<double> trace;
        for (int i = 0; i < 40; ++i) {
            if (i % 7 == 0) game.spawn(i % 3 + 1);
            game.step();
            double sum = 0;
            for (const auto& h : game.world.recordPool(game.type("traffic.Signal"))->handles())
                sum += game.row("traffic.Signal", h)[2] * (h.slot + 1);
            trace.push_back(sum);
        }
        return trace;
    };
    CHECK(run() == run());
}

// R09: a Lua game replays from its recording; an edited script is reported as a rebound module and
// the first differing tick, and comparing runs names the system and field. Spawns record origins.
const char* walkers = R"(return {
    name = "walk",
    register = function(api)
        api.component("walk.Walker", {x = api.number{}, rolls = api.integer{}})
        api.system{
            name = "walk.move", phase = "pregame", writes = {"walk.Walker"},
            run = function(ctx)
                ctx:query({"walk.Walker"}, function(b)
                    local w = b.Walker
                    for i = 1, b.n do
                        w.x[i] = w.x[i] + ctx:random()
                        w.rolls[i] = w.rolls[i] + ctx:random(1, 6)
                    end
                end)
            end,
        }
        api.system{
            name = "walk.spawn", phase = "postgame", writes = {"walk.Walker", "core.Origin"},
            run = function(ctx)
                if ctx:pressed("spawn") then
                    ctx:spawn{["walk.Walker"] = {}}
                end
            end,
        }
    end,
})";

struct Replayable {
    World world;
    Simulation simulation{world};
    std::unique_ptr<Modules> modules;
    explicit Replayable(std::string text) {
        ok(haniya::world::installOrigins(world));
        modules = value(Modules::load(simulation, {source("walk", std::move(text))}));
        ok(simulation.seed(11));
        ok(simulation.start());
    }
};

void replays() {
    namespace w = haniya::world;
    const std::vector<w::ActionInput> inputs{{w::Tick{5}, "spawn", 1}, {w::Tick{6}, "spawn", 0}, {w::Tick{20}, "spawn", 1}, {w::Tick{21}, "spawn", 0}};
    w::Recording recording;
    {
        Replayable game(walkers);
        for (const auto& i : inputs) ok(game.simulation.actions().queue(i.tick, i.action, i.value));
        w::Recorder recorder(game.simulation);
        for (int i = 0; i < 90; ++i) {
            value(game.simulation.step());
            recorder.capture();
        }
        recording = recorder.finish(game.modules->bindings());
        CHECK(game.world.size() == 2 && recording.bindings.size() == 1 && recording.bindings[0].kind == "module");
        // Each spawn knows its module, system, line and tick.
        const auto spawned = *game.world.live(0);
        const auto* origin = w::originOf(game.world, spawned);
        CHECK(origin && origin->module == "walk" && origin->system == "walk.spawn" && origin->tick.value == 5);
        CHECK(origin->location == "Modules/walk.lua:21");
        const auto* row = std::as_const(game.world).record(*game.world.typeNamed("walk.Walker"), spawned);
        CHECK(row[0] >= 84 && row[0] <= 504 && row[0] == std::floor(row[0]));  // Fields sort by name: rolls, x.
    }
    const auto text = w::encode(recording);
    {
        Replayable same(walkers);
        const auto report = value(w::replay(value(w::decode(text)), same.simulation, [&] { return same.modules->bindings(); }));
        CHECK(report.matches() && !report.rebound() && report.compared == 90);
    }
    const auto edited = replace(walkers, "w.x[i] = w.x[i] + ctx:random()",
                                "w.x[i] = w.x[i] + ctx:random() + (ctx.tick >= 50 and 0.5 or 0)");
    {
        Replayable candidate(edited);
        const auto report = value(w::replay(recording, candidate.simulation, [&] { return candidate.modules->bindings(); }));
        CHECK(report.rebound() && report.mismatches.size() == 1 && report.mismatches[0].what == "module" &&
              report.mismatches[0].name == "walk" && report.mismatches[0].recorded != report.mismatches[0].current);
        CHECK(report.divergedAt && report.divergedAt->value == 50);
        CHECK(report.parts.size() == 1 && report.parts[0].name == "walk.Walker");
    }
    {
        Replayable a(walkers), b(edited);
        const auto d = value(w::compareRuns(a.simulation, b.simulation, inputs, 90, a.modules->fieldNames()));
        CHECK(d && d->tick.value == 50 && d->system == "walk.move" && !d->entities.empty());
        CHECK(d->entities[0].fields.size() == 1 && d->entities[0].fields[0].field == "walk.Walker.x");
        CHECK(std::abs(d->entities[0].fields[0].actual - d->entities[0].fields[0].expected - 0.5) < 1e-9);
    }
    {
        Replayable bad(replace(walkers, "ctx:random(1, 6)", "ctx:random(6, 1)"));
        ok(bad.simulation.actions().queue(w::Tick{0}, "spawn", 1));
        value(bad.simulation.step());
        const auto failed = bad.simulation.step();
        CHECK(std::holds_alternative<Error>(failed) &&
              std::get<Error>(failed).message == "tick 1: Modules/walk.lua:12: random interval is empty");
    }
}

void structure() {
    const char* builder = R"(return {
    name = "builder",
    register = function(api)
        api.component("builder.Block", {size = api.vec3{default = {1, 1, 1}}, owner = api.entity()})
        api.system{name = "builder.place", phase = "pregame", writes = {"builder.Block", "core.Transform"},
            run = function(ctx)
                if ctx.tick == 0 then
                    local root = ctx:spawn{["core.Transform"] = {position = {0, 0, 0}}}
                    ctx:add(root, "builder.Block", {size = {2, 3, 4}})
                elseif ctx.tick == 1 then
                    ctx:query({"builder.Block", "core.Transform"}, function(b)
                        for i = 1, b.n do
                            b.Block.size.y[i] = b.Block.size.y[i] * 2
                            b.Transform.position.x[i] = 7
                        end
                    end)
                elseif ctx.tick == 2 then
                    ctx:query({"builder.Block"}, function(b)
                        for i = 1, b.n do
                            local block = ctx:get(b.entity[i], "builder.Block")
                            ctx:set(b.entity[i], "builder.Block", {owner = b.entity[i], size = {block.size.x, 1, 1}})
                            ctx:spawn{["builder.Block"] = {owner = b.entity[i]}}
                        end
                    end)
                elseif ctx.tick == 3 then
                    ctx:query({"builder.Block"}, function(b)
                        for i = 1, b.n do
                            if b.Block.owner[i] ~= b.entity[i] then ctx:destroy(b.entity[i]) end
                        end
                    end)
                end
            end}
    end}
)";
    Game game({source("builder", builder)});
    const auto root = game.step().spawned.at(0);
    CHECK(game.row("builder.Block", root)[2] == 2 && game.row("builder.Block", root)[0] == 0);
    game.step();
    CHECK(game.row("builder.Block", root)[3] == 6);
    CHECK(std::get<haniya::world::Affine>(game.world.worldTransform(root)).origin.x == 7);
    const auto child = game.step().spawned.at(0);
    CHECK(game.row("builder.Block", root)[0] == root.slot && game.row("builder.Block", root)[1] == root.generation);
    CHECK(game.row("builder.Block", child)[0] == root.slot && game.world.size() == 2);
    game.step();
    CHECK(!game.world.alive(child) && game.world.alive(root) && game.world.size() == 1);
}
}

int main() {
    try {
        basics();
        batches();
        diagnostics();
        loading();
        reloading();
        determinism();
        structure();
        replays();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
