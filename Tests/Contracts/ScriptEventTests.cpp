// Events between TypeScript and C++ systems: types, order, reload and digests.
#include <haniya/script/Events.hpp>
#include <haniya/script/Host.hpp>
#include <haniya/world/Replay.hpp>
#include <iostream>
#include <stdexcept>

namespace {
using namespace haniya;

void check(bool cond, const std::string& msg) {
    if (!cond) throw std::runtime_error("ScriptEventTests failed: " + msg);
}
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
void ok(const world::Status& s) {
    if (s) throw std::runtime_error(s->path + ": " + s->message);
}

struct Hit {
    float power{};
    std::array<float, 3> at{};
    std::uint64_t who{};
    std::string tag;
    bool last{};
};
struct Private { int n{}; };

struct Fixture {
    world::World world;
    world::Simulation sim{world};
    std::vector<Hit> heard;
    std::unique_ptr<script::Host> host;

    Fixture() {
        ok(script::registerEvent<Hit>(sim, "game.Hit", {script::eventField("power", &Hit::power), script::eventField("at", &Hit::at),
                                                        script::eventField("who", &Hit::who), script::eventField("tag", &Hit::tag),
                                                        script::eventField("last", &Hit::last)}));
        ok(sim.registerEvent<Private>("engine.Private"));
        // A C++ system hears what scripts emit and answers with the same event.
        ok(sim.addSystem({"cpp.echo", world::Phase::PostGame, {"game.Hit"}, {"game.Hit"}, {}, {}, [this](world::StepContext& step) -> world::Status {
            for (const auto& hit : step.events<Hit>()) {
                heard.push_back(hit);
                if (hit.tag != "ts") continue;
                if (auto e = step.emit(Hit{hit.power * 2, hit.at, hit.who, "cpp", true})) return e;
            }
            return {};
        }}));
    }
    world::Status load(std::string code) {
        auto h = script::Host::load(sim, {{"main.js", std::move(code)}});
        if (auto* e = std::get_if<world::Error>(&h)) return *e;
        host = std::get<0>(std::move(h));
        return sim.start();
    }
};

const std::string kGame = R"(
import { defineEvent, defineSystem, f32, vec3, entity, str, bool, i32 } from "@haniya/engine";
const Hit = defineEvent("game.Hit", { power: f32(1), at: vec3(), who: entity(), tag: str(), last: bool() });
const Note = defineEvent("game.Note", { from: str("nobody"), n: i32(7) });
let id = null;
defineSystem({ name: "a.one", writes: [Hit, Note], run(ctx) {
  if (ctx.tick === 0n) {
    id = ctx.spawn();
    ctx.emit(Hit, { power: 2.5, at: [1, 2, 3], who: id, tag: "ts" });
  }
  ctx.emit(Note, { from: "one", n: Number(ctx.tick) });
} });
defineSystem({ name: "a.two", after: ["a.one"], writes: [Note], run(ctx) { ctx.emit(Note, { from: "two" }); ctx.emit(Note); } });
defineSystem({ name: "z.read", phase: "PostGame", reads: [Hit, Note], run(ctx) {
  for (const h of ctx.events(Hit)) if (h.tag === "cpp") {
    ctx.metric("power", h.power); ctx.metric("z", h.at[2]); ctx.metric("who", h.who === id && h.last === true ? 1 : 0);
  }
  const notes = ctx.events(Note).map((n) => n.from + n.n).join(" ");
  const expected = ctx.tick === 0n ? "" : `one${ctx.tick - 1n} two7 nobody7`;
  if (notes !== expected) throw new Error("notes: " + notes + " instead of " + expected);
} });
)";

void testBothWays() {
    Fixture f;
    ok(f.load(kGame));
    for (int i = 0; i < 4; ++i) ok(f.sim.step());
    check(f.heard.size() == 2 && f.heard[0].tag == "ts" && f.heard[0].power == 2.5f && f.heard[0].at[1] == 2 && f.heard[0].who, "C++ hears TS");
    check(f.heard[1].tag == "cpp" && f.heard[1].last, "C++ hears itself");
    const auto m = f.host->metrics();
    check(m.at("power") == 5 && m.at("z") == 3 && m.at("who") == 1, "TS hears C++");
    check(f.host->describe().find(R"("name":"game.Hit","native":true)") != std::string::npos &&
              f.host->describe().find(R"("name":"game.Note","native":false)") != std::string::npos, "events in describe");
    // The digest covers what waits to be read, not only how many.
    auto part = [&](std::string_view name) {
        for (const auto& p : world::digest(f.sim).parts) if (p.name == name) return p.hash;
        throw std::runtime_error("no part");
    };
    const auto before = part("event:game.Note");
    ok(f.sim.step());
    check(before != part("event:game.Note"), "another tick, another note");
}

void testRefusals() {
    const auto fails = [](const std::string& code, base::ErrorCode kind, const std::string& says) {
        Fixture f;
        auto e = f.load("import { defineEvent, defineSystem, defineComponent, f32, i32, str } from \"@haniya/engine\";\n" + code);
        if (!e) {
            auto r = f.sim.step();
            if (auto* err = std::get_if<world::Error>(&r)) e = *err;
        }
        check(bool(e), "refused: " + code);
        const auto text = e->path + ": " + e->message;
        check(e->code == kind && text.find(says) != std::string::npos, "expected '" + says + "', got " + text);
    };
    using C = base::ErrorCode;
    fails(R"(defineEvent("game.Hit", { power: i32() });)", C::Conflict, "at: vec3, last: bool, power: f32, tag: string, who: entity }, not { power: i32 }");
    fails(R"(defineEvent("engine.Private", {});)", C::Conflict, "scripts and extensions cannot use");
    fails(R"(defineEvent("core.X", {});)", C::InvalidValue, "invalid event name");
    fails(R"(defineComponent("a", {}); defineEvent("a", {});)", C::DuplicateComponent, "already defined");
    const std::string base = "const E = defineEvent(\"e\", { n: i32(), s: str() });\n";
    fails(base + R"(defineSystem({ name: "s", run(ctx) { ctx.emit(E); } });)", C::Undeclared, "writes");
    fails(base + R"(defineSystem({ name: "s", run(ctx) { ctx.events(E); } });)", C::Undeclared, "reads");
    fails(base + R"(defineSystem({ name: "s", writes: [E], run(ctx) { ctx.emit(E, { n: 1.5 }); } });)", C::InvalidValue, "expected 32-bit");
    fails(base + R"(defineSystem({ name: "s", writes: [E], run(ctx) { ctx.emit(E, { m: 1 }); } });)", C::InvalidValue, "event has no such field");
}

void testReload() {
    Fixture f;
    const std::string head = "import { defineEvent, defineSystem, i32, str, f32 } from \"@haniya/engine\";\n";
    ok(f.load(head + R"(const E = defineEvent("e", { n: i32(), s: str() }); const G = defineEvent("gone", {});
defineSystem({ name: "s", writes: [E, G], run(ctx) { ctx.emit(E, { n: 5, s: "x" }); } });)"));
    ok(f.sim.step());
    // A failing reload leaves the events as they were.
    auto bad = f.host->reload({{"main.js", head + R"(defineEvent("new", {}); defineSystem({ name: "s", reads: ["nothing"], run() {} });)"}});
    check(bad.has_value(), "unknown name refused");
    check(f.sim.hasChannel("gone") && !f.sim.hasChannel("new"), "nothing changed");
    ok(f.host->reload({{"main.js", head + R"(const E = defineEvent("e", { n: i32(), more: f32(1.5) });
defineSystem({ name: "s", reads: [E], run(ctx) { for (const e of ctx.events(E)) { ctx.metric("n", e.n); ctx.metric("more", e.more); } } });)"}}));
    check(!f.sim.hasChannel("gone"), "an event no module defines is gone");
    ok(f.sim.step());
    check(f.host->metrics().at("n") == 5 && f.host->metrics().at("more") == 1.5, "waiting events keep the fields that are still there");
}
}  // namespace

int main() {
    try {
        testBothWays();
        testRefusals();
        testReload();
        std::cout << "ScriptEventTests: all passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
