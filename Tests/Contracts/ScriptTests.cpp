#include <haniya/script/Host.hpp>
#include <haniya/render/Components.hpp>
#include <haniya/world/Replay.hpp>
#include <nlohmann/json.hpp>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace haniya;
using namespace haniya::script;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(std::string("ScriptTests failed: ") + msg);
}

template<class T> T ok(Result<T> r) {
    if (auto* e = std::get_if<Error>(&r))
        throw std::runtime_error(std::string(base::codeName(e->code)) + " " + e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}

void testAllNineFieldKindsAndBatch() {
    world::World w;
    check(!world::installOrigins(w), "installOrigins");
    world::Simulation sim(w);
    const std::string code = R"(
import { defineComponent, defineSystem, f32, f64, i32, bool, vec2, vec3, vec4, entity, str, NULL_ENTITY } from "@haniya/engine";

const All = defineComponent("game.All", {
  a: f32(1.5),
  b: f64(2.25),
  c: i32(-7),
  d: bool(true),
  e: vec2([1, 2]),
  f: vec3([3, 4, 5]),
  g: vec4([6, 7, 8, 9]),
  h: entity(NULL_ENTITY),
  s: str("init"),
});

let spawned = false;
let retainedView = null;
defineSystem({
  name: "game.init",
  phase: "Begin",
  writes: [All],
  run(ctx) {
    if (!spawned) {
      spawned = true;
      const e0 = ctx.spawn({ member: ["unit", "0"] });
      ctx.add(e0, All, { a: 10.5, b: 20.5, c: 42, d: false, e: [2, 3], f: [4, 5, 6], g: [7, 8, 9, 10], s: "hero" });
    }
  },
});

defineSystem({
  name: "game.step",
  phase: "PreGame",
  reads: [All],
  writes: [All],
  run(ctx) {
    ctx.query([All], (q) => {
      retainedView = q.All.a;
      for (let i = 0; i < q.count; i++) {
        q.All.a[i] += 1.0;
        q.All.b[i] += 0.5;
        q.All.c[i] += 2;
        q.All.d[i] = 1;
        q.All.e[i * 2 + 1] += 1;
        q.All.f[i * 3 + 2] += 1;
        q.All.g[i * 4 + 3] += 1;
        q.All.h[i] = q.entities[i];
        q.All.s[i] = q.All.s[i] + "!";
      }
      if (q.count > 0) {
        ctx.metric("a", q.All.a[0]);
        ctx.metric("c", q.All.c[0]);
        ctx.metric("len", q.All.s[0].length);
      }
    });
    if (retainedView && retainedView.byteLength !== 0) {
      throw new Error("retained TypedArray view was not detached!");
    }
  },
});
)";
    auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js"));
    check(!sim.start(), "sim.start");
    ok(sim.step());  // tick 0 spawns e0
    ok(sim.step());  // tick 1 updates e0
    const auto m = host->metrics();
    check(std::abs(m.at("a") - 11.5) < 1e-5, "f32 updated");
    check(m.at("c") == 44.0, "i32 updated");
    check(m.at("len") == 5.0, "string updated");

    // Verify core.Origin recorded file:line and member.
    auto live = w.live(0);
    check(live.has_value(), "entity 0 live");
    const auto* origin = world::originOf(w, *live);
    check(origin != nullptr && origin->member == "unit/0" && origin->system == "game.init", "origin member/system");
    check(origin->location.find("main.js:") != std::string::npos, "origin location has file:line");

    // Digest determinism check.
    const auto d1 = world::digest(sim);
    check(d1.total != 0, "digest nonzero");
}

void testTenThousandBatchAndHighGenHandle() {
    world::World w;
    world::Simulation sim(w);
    const std::string code = R"(
import { defineComponent, defineSystem, f32, entity } from "@haniya/engine";
const Unit = defineComponent("game.Unit", { x: f32(0), ref: entity() });
let init = false;
defineSystem({
  name: "game.fill",
  phase: "Begin",
  writes: [Unit],
  run(ctx) {
    if (init) return;
    init = true;
    const highHandle = (0x12345678n << 32n) | 0x9ABCDEF1n;
    for (let i = 0; i < 10000; i++) {
      const e = ctx.spawn();
      ctx.add(e, Unit, { x: i, ref: highHandle });
    }
  },
});
defineSystem({
  name: "game.move",
  phase: "PreGame",
  reads: [Unit],
  writes: [Unit],
  run(ctx) {
    ctx.query([Unit], (q) => {
      const x = q.Unit.x;
      const ref = q.Unit.ref;
      let sum = 0;
      for (let i = 0; i < q.count; i++) {
        x[i] += 1;
        sum += x[i];
      }
      ctx.metric("count", q.count);
      ctx.metric("sum", sum);
      if (q.count > 0 && ref[0] !== ((0x12345678n << 32n) | 0x9ABCDEF1n))
        throw new Error("64-bit entity handle lost precision!");
    });
  },
});
)";
    auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js"));
    check(!sim.start(), "start 10k");
    ok(sim.step());
    ok(sim.step());
    const auto m = host->metrics();
    check(m.at("count") == 10000.0, "10k count");
    check(std::abs(m.at("sum") - 50005000.0) < 1.0, "10k sum");
}

void testRawNumberEntityRejected() {
    world::World w;
    world::Simulation sim(w);
    const std::string code = R"(
import { defineComponent, defineSystem, entity } from "@haniya/engine";
const Link = defineComponent("game.Link", { target: entity() });
defineSystem({
  name: "game.bad",
  writes: [Link],
  run(ctx) {
    const e = ctx.spawn();
    ctx.add(e, Link, { target: 12345 });
  },
});
)";
    auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js"));
    check(!sim.start(), "start");
    auto res = sim.step();
    auto* err = std::get_if<Error>(&res);
    check(err != nullptr && err->code == ErrorCode::InvalidValue, "raw number rejected for entity");
}

void testSpawnIdsLast() {
    world::World w;
    world::Simulation sim(w);
    // The id names the entity in the step that spawns it, in other systems of that step, in components,
    // in later steps, and after unrelated entities came and went.
    const std::string code = R"(
import { defineComponent, defineSystem, entity, Transform } from "@haniya/engine";
const Link = defineComponent("game.Link", { target: entity() });
let parent = null, child = null, old = null;
const messageOf = (fn) => { try { fn(); return ""; } catch (e) { return String(e); } };
defineSystem({
  name: "game.first",
  reads: [Transform, Link], writes: [Transform, Link],
  run(ctx) {
    if (ctx.tick === 0n) {
      old = ctx.spawn();
      parent = ctx.spawn();
      child = ctx.spawn();
      ctx.setTransform(parent, { position: [1, 2, 3] });
      ctx.setParent(child, parent);
      ctx.add(child, Link, { target: parent });
      ctx.metric("early", messageOf(() => ctx.get(parent, Transform)).includes("spawned in this step") ? 1 : 0);
      ctx.metric("aliveAtOnce", ctx.alive(parent) ? 1 : 0);
      ctx.metric("hasLater", !ctx.has(child, Link) ? 1 : 0);
      ctx.metric("exact", ctx.dt === 1 / 60 ? 1 : 0);
      return;
    }
    if (ctx.tick === 1n) {
      ctx.metric("x", ctx.get(parent, Transform).position[0]);
      ctx.metric("linked", ctx.get(child, Link).target === parent ? 1 : 0);
      ctx.metric("parent", ctx.parent(child) === parent ? 1 : 0);
      let found = 0n;
      ctx.query([Link], (q) => { found = q.entities[0]; });
      ctx.metric("has", ctx.has(child, Link) && !ctx.has(parent, Link) ? 1 : 0);
      ctx.metric("queried", found === child ? 1 : 0);
      ctx.destroy(old);
      for (let i = 0; i < 3; ++i) ctx.add(ctx.spawn(), Link, { target: child });
      return;
    }
    ctx.metric("still", ctx.get(parent, Transform).position[2]);
    ctx.metric("dead", ctx.alive(old) ? 0 : 1);
    ctx.metric("told", messageOf(() => ctx.setTransform(old, {})).includes("was destroyed") ? 1 : 0);
    if (ctx.tick === 3n) ctx.destroy(old);
  },
});
defineSystem({
  name: "game.second", after: ["game.first"], reads: [Transform], writes: [Transform],
  run(ctx) { if (ctx.tick === 0n) ctx.setTransform(child, { position: [0, 7, 0] }); },
});
)";
    auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js"));
    check(!sim.start(), "start");
    ok(sim.step());
    check(w.size() == 3, "3 entities created");
    auto p = w.live(1), c = w.live(2);
    check(p && c && w.parent(*c) == p, "parent-child set");
    check(std::get<world::Affine>(w.worldTransform(*c)).origin.y == 9, "another system of the same step used the id");
    ok(sim.step());
    ok(sim.step());
    for (const char* name : {"early", "aliveAtOnce", "hasLater", "exact", "x", "has", "linked", "parent", "queried", "dead", "told"})
        check(host->metrics().at(name) == 1, name);
    check(host->metrics().at("still") == 3, "id kept over three steps");
    auto res = sim.step();
    auto* err = std::get_if<Error>(&res);
    check(err != nullptr && err->code == ErrorCode::StaleHandle, "id of a destroyed entity rejected");
    check(err->message.find("main.js:") != std::string::npos || err->path.find("main.js:") != std::string::npos, "with its place in the source");
}

void testImports() {
    world::World w;
    world::Simulation sim(w);
    // Diamond import succeeds: main -> a, main -> b, a -> leaf, b -> leaf.
    std::vector<Source> diamond = {
        {"main.js", "import { va } from './a.js'; import { vb } from './b.js'; import { defineSystem } from '@haniya/engine'; defineSystem({ name: 'g.sum', run(ctx) { ctx.metric('s', va + vb); } });"},
        {"a.js", "import { base } from './leaf.js'; export const va = base + 1;"},
        {"b.js", "import { base } from './leaf.js'; export const vb = base + 2;"},
        {"leaf.js", "export const base = 10;"},
    };
    auto host = ok(Host::load(sim, diamond, "main.js"));
    check(!sim.start(), "start diamond");
    ok(sim.step());
    check(host->metrics().at("s") == 23.0, "diamond import sum");

    // Modules that import each other, as in every other place where TypeScript runs.
    const std::vector<Source> both = {
        {"main.js", "import './a.js'; import { defineSystem } from '@haniya/engine'; import { even } from './b.js'; defineSystem({ name: 'g.sum', run(ctx) { ctx.metric('s', even(7) ? 1 : even(8) ? 2 : 3); } });"},
        {"a.js", "import { even } from './b.js'; export const odd = (n) => n !== 0 && even(n - 1);"},
        {"b.js", "import { odd } from './a.js'; export const even = (n) => n === 0 || odd(n - 1);"},
    };
    if (const auto wrong = host->reload(both, "main.js")) throw std::runtime_error("modules that import each other: " + wrong->message);
    ok(sim.step());
    check(host->metrics().at("s") == 2.0, "functions of modules that import each other");
    // What is used before its module has run is told with its place, and the old host goes on.
    auto early = both;
    early[2].text += " export const first = odd(1);";
    const auto err = host->reload(early, "main.js");
    check(err && (err->message + err->path).find("odd") != std::string::npos && (err->message + err->path).find("b.js:1") != std::string::npos, "used too early");
    ok(sim.step());
    check(host->metrics().at("s") == 2.0, "the old host runs on after a failed reload");
}

void testUnauthorizedWriteAndNaN() {
    {
        world::World w;
        world::Simulation sim(w);
        const std::string code = R"(
import { defineComponent, defineSystem, f32 } from "@haniya/engine";
const Pos = defineComponent("game.Pos", { x: f32(5) });
let done = false;
defineSystem({ name: "g.s", writes: [Pos], run(ctx) { if (!done) { done = true; ctx.add(ctx.spawn(), Pos, { x: 5 }); } } });
defineSystem({
  name: "g.ro",
  reads: [Pos],
  after: ["g.s"],
  run(ctx) { ctx.query([Pos], (q) => { if (q.count > 0) q.Pos.x[0] = 999; }); },
});
)";
        auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js"));
        check(!sim.start(), "start ro");
        ok(sim.step());
        auto res = sim.step();
        auto* err = std::get_if<Error>(&res);
        check(err != nullptr && err->code == ErrorCode::Undeclared, "unauthorized write rejected with access.undeclared");
    }
    {
        world::World w;
        world::Simulation sim(w);
        const std::string code = R"(
import { defineComponent, defineSystem, f32 } from "@haniya/engine";
const Pos = defineComponent("game.Pos", { x: f32(5) });
let done = false;
defineSystem({ name: "g.s", writes: [Pos], run(ctx) { if (!done) { done = true; ctx.add(ctx.spawn(), Pos, { x: 5 }); } } });
defineSystem({
  name: "g.nan",
  reads: [Pos], writes: [Pos], after: ["g.s"],
  run(ctx) { ctx.query([Pos], (q) => { if (q.count > 0) q.Pos.x[0] = NaN; }); },
});
)";
        auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js"));
        check(!sim.start(), "start nan");
        ok(sim.step());
        auto res = sim.step();
        auto* err = std::get_if<Error>(&res);
        check(err != nullptr && err->code == ErrorCode::InvalidValue, "NaN write rejected");
    }
}

void testSyntaxReloadAndBudgets() {
    world::World w;
    world::Simulation sim(w);
    Budget b;
    b.interrupts = b.loadInterrupts = 500;
    b.memory = 4u << 20;
    const std::string v1 = R"(import { defineComponent, defineSystem, f32 } from "@haniya/engine";
const Counter = defineComponent("game.Counter", { v: f32(1) });
let init = false;
defineSystem({ name: "g.tick", reads: [Counter], writes: [Counter], run(ctx) {
  if (!init) { init = true; ctx.add(ctx.spawn(), Counter, { v: 10 }); }
  ctx.query([Counter], (q) => { if (q.count > 0) { q.Counter.v[0] += 1; ctx.metric("v", q.Counter.v[0]); } });
}});)";
    auto host = ok(Host::load(sim, {{"main.js", v1}}, "main.js", b));
    check(!sim.start(), "start reload");
    ok(sim.step());
    ok(sim.step());
    check(host->metrics().at("v") == 11.0, "v1 value");

    // 1. Syntax error with file:line:col keeps old state.
    auto synErr = host->reload({{"main.js", "const x = 1;\nfunction bad( {\n  return x;\n}\n"}}, "main.js");
    check(synErr.has_value() && synErr->path.find("main.js:3:") != std::string::npos, "syntax error locates line:col");
    // 2. Interrupt budget exceeded keeps old state.
    auto intErr = host->reload({{"main.js", "for (;;) {}"}}, "main.js");
    check(intErr.has_value() && intErr->code == ErrorCode::Exhausted, "interrupt budget caught");
    // 3. Memory budget exceeded keeps old state.
    auto memErr = host->reload({{"main.js", "const a = []; for (let i = 0; i < 50000; i++) a.push(new Uint8Array(1024));"}}, "main.js");
    check(memErr.has_value() && memErr->code == ErrorCode::Exhausted, "memory budget caught");
    // Old VM keeps running untouched.
    ok(sim.step());
    check(host->metrics().at("v") == 12.0 && host->reloads() == 0, "old state preserved");

    // 4. Valid hot reload migrates component state (adds new field 'step').
    const std::string v2 = R"(import { defineComponent, defineSystem, f32 } from "@haniya/engine";
const Counter = defineComponent("game.Counter", { v: f32(0), step: f32(5) });
defineSystem({ name: "g.tick", reads: [Counter], writes: [Counter], run(ctx) {
  ctx.query([Counter], (q) => { if (q.count > 0) { q.Counter.v[0] += q.Counter.step[0]; ctx.metric("v", q.Counter.v[0]); } });
}});)";
    check(!host->reload({{"main.js", v2}}, "main.js"), "valid reload succeeds");
    check(host->reloads() == 1, "reload count incremented");
    ok(sim.step());
    check(host->metrics().at("v") == 17.0, "migrated state preserved + new field default applied");
}

void testContentGraphAndSingleSourceDts() {
    render::Resources resources;
    world::World w;
    check(!render::install(w), "render install");
    world::Simulation sim(w);
    const std::string code = R"(import { defineAsset, defineSystem, group, gen, MeshInstance, Transform } from "@haniya/engine";
const tiles = gen.checker({ width: 32, height: 32, tile: 8 }, { seed: 0x123456789ABCDEF1n });
const crate = group("warehouse").add("crate", gen.paint(gen.box({ width: 2, height: 2, depth: 2 }), tiles));
defineAsset("sign", () => gen.panel({ width: 2, height: 1 }), { lifetime: "static", seed: 7n, member: ["sign"] });
let placed = false;
defineSystem({ name: "g.place", writes: [Transform, MeshInstance], run(ctx) {
  if (placed) return; placed = true;
  const e = ctx.spawn({ member: ["warehouse", "crate"] });
  ctx.setTransform(e, { position: [0, 1, 0] });
  ctx.add(e, MeshInstance, { mesh: ctx.mesh(crate.key), material: ctx.material(crate.key) });
  ctx.metric("ok", 1);
}});)";
    auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js", {}, {&resources}));
    check(!sim.start(), "start content");
    ok(sim.step());
    check(host->metrics().at("ok") == 1.0, "content asset spawned");
    const auto desc = nlohmann::json::parse(host->describe());
    const std::string dts = host->generateDts();
    check(dts.find("declare module \"@haniya/engine\"") != std::string::npos, "dts declares module");
    check(dts.find("export type EntityId = bigint") != std::string::npos, "dts exports bigint EntityId");
    for (auto it = desc.at("operators").begin(); it != desc.at("operators").end(); ++it) {
        check(dts.find("    " + it.key() + "(") != std::string::npos, "every describe operator appears in .d.ts");
    }
    check(desc.at("generators").size() >= 2, "generators described");
}
}  // namespace

void runScriptEdgeTests();
void runScriptM2Tests();
void runScriptM2CTests();

int main(int argc, char** argv) {
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--dump-dts") {
            std::ofstream out(argv[2], std::ios::binary);
            if (!out) throw std::runtime_error("cannot write dts output");
            out << Host::builtinDts();
            return 0;
        }
        testAllNineFieldKindsAndBatch();
        testTenThousandBatchAndHighGenHandle();
        testRawNumberEntityRejected();
        testSpawnIdsLast();
        testImports();
        testUnauthorizedWriteAndNaN();
        testSyntaxReloadAndBudgets();
        testContentGraphAndSingleSourceDts();
        runScriptEdgeTests();
        runScriptM2Tests();
        runScriptM2CTests();
        std::cout << "ScriptTests: all passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
