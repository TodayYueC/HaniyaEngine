#include <haniya/script/Host.hpp>
#include <haniya/render/Components.hpp>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace haniya;
using namespace haniya::script;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(std::string("ScriptEdgeTests failed: ") + msg);
}
template<class T> T ok(Result<T> r) {
    if (auto* e = std::get_if<Error>(&r))
        throw std::runtime_error(std::string(base::codeName(e->code)) + " " + e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}

Error expectStepFail(const std::string& code, Services services = {}) {
    world::World w;
    check(!render::install(w), "render install");
    world::Simulation sim(w);
    auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js", {}, std::move(services)));
    check(!sim.start(), "sim start");
    auto r0 = sim.step();
    if (auto* e = std::get_if<Error>(&r0)) return *e;
    auto r1 = sim.step();
    if (auto* e = std::get_if<Error>(&r1)) return *e;
    throw std::runtime_error("expected step failure but succeeded");
}

void testCoreSetAndRemove() {
    render::Resources res;
    world::World w;
    check(!render::install(w), "render install");
    world::Simulation sim(w);
    const std::string code = R"(
import { defineSystem, Transform, MeshInstance, Canvas, Light, Lens } from "@haniya/engine";
let e = 0n;
defineSystem({
  name: "g.core",
  reads: [Transform],
  writes: [Transform, MeshInstance, Canvas, Light, Lens],
  run(ctx) {
    if (ctx.tick === 0n) {
      const mesh = ctx.createMesh({ positions: [0,0,0, 1,0,0, 0,1,0], indices: [0,1,2] });
      const mat = ctx.createMaterial({ baseColor: [1,1,1,1], unlit: true });
      const p = ctx.spawn();
      ctx.setTransform(p, { position: [1, 2, 3] });
      ctx.add(p, MeshInstance, { mesh, material: mat, tint: [1, 1, 1, 1] });
      ctx.add(p, Canvas, { layer: 1, order: 2, scissor: [0, 0, 0.5, 1] });
      ctx.add(p, Light, { kind: "point", intensity: 2, range: 10 });
      ctx.add(p, Lens, { orthographic: true, height: 10 });
    } else if (ctx.tick === 1n) {
      ctx.query([Transform], (q) => { e = q.entities[0]; });
      ctx.set(e, MeshInstance, { tint: [0.25, 0.5, 0.75, 0.8] });
      ctx.set(e, Canvas, { order: 9, scissor: null });
      ctx.set(e, Light, { intensity: 5.5 });
      ctx.set(e, Lens, { height: 24 });
      ctx.set(e, Transform, { position: [9, 8, 7] });
    } else if (ctx.tick === 2n) {
      ctx.remove(e, Light);
      ctx.remove(e, Canvas);
    }
  },
});
)";
    auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js", {}, {&res}));
    check(!sim.start(), "start core");
    ok(sim.step());
    ok(sim.step());
    auto h = *w.live(0);
    const auto* mi = w.find<render::MeshInstance>(h);
    const auto* cv = w.find<render::Canvas>(h);
    const auto* lt = w.find<render::Light>(h);
    const auto* ln = w.find<render::Lens>(h);
    const auto* tr = std::as_const(w).find<world::Transform>(h);
    check(mi && std::abs(mi->tint.r - 0.25f) < 1e-5f && std::abs(mi->tint.a - 0.8f) < 1e-5f, "set MeshInstance tint");
    check(cv && cv->order == 9 && !cv->clip, "set Canvas clears scissor on null");
    check(lt && std::abs(lt->intensity - 5.5f) < 1e-5f, "set Light intensity");
    check(ln && std::abs(ln->height - 24.0f) < 1e-5f, "set Lens height");
    check(tr && std::abs(tr->position.x - 9.0f) < 1e-5f && std::abs(tr->scale.x - 1.0f) < 1e-5f, "set Transform preserves scale");
    ok(sim.step());
    check(!w.has<render::Light>(h) && !w.has<render::Canvas>(h), "remove core Light and Canvas");
}

void testStrictBoundaryErrors() {
    render::Resources res;
    Services svc;
    svc.resources = &res;
    svc.playSound = [](const SoundPlay&) -> Status { return {}; };
    svc.measureText = [](std::string_view, const TextStyle&) -> Result<TextMetrics> { return TextMetrics{10, 10, 0, 10, 0, 10, 1, 0}; };
    svc.setLabel = [](world::StepContext&, world::Target, const LabelDesc&) -> Status { return {}; };

    auto e1 = expectStepFail(R"(import { defineSystem } from "@haniya/engine"; defineSystem({ name: "g.s", run(ctx) { ctx.playSound("a", { gain: "loud" }); } });)", svc);
    check(e1.code == ErrorCode::InvalidValue, "gain string rejected");

    auto e2 = expectStepFail(R"(import { defineSystem } from "@haniya/engine"; defineSystem({ name: "g.s", run(ctx) { ctx.playSound("a", { gain: NaN }); } });)", svc);
    check(e2.code == ErrorCode::InvalidValue, "gain NaN rejected");

    auto e3 = expectStepFail(R"(import { defineSystem } from "@haniya/engine"; defineSystem({ name: "g.s", run(ctx) { ctx.measureText("hi", { align: "middle" }); } });)", svc);
    check(e3.code == ErrorCode::InvalidValue, "invalid align rejected");

    auto e4 = expectStepFail(R"(import { defineSystem } from "@haniya/engine"; defineSystem({ name: "g.s", run(ctx) { ctx.setLabel(ctx.spawn(), { text: "x", color: "bad" }); } });)", svc);
    check(e4.code == ErrorCode::InvalidValue, "invalid label color rejected");

    auto e5 = expectStepFail(R"(import { defineSystem, Light } from "@haniya/engine"; defineSystem({ name: "g.s", writes: [Light], run(ctx) { ctx.add(ctx.spawn(), Light, { kind: "area" }); } });)", svc);
    check(e5.code == ErrorCode::InvalidValue, "invalid light kind rejected");

    auto e6 = expectStepFail(R"(import { defineSystem } from "@haniya/engine"; defineSystem({ name: "g.s", run(ctx) { ctx.createTexture({ width: 1, height: 1, format: "rgb8", pixels: new Uint8Array(4) }); } });)", svc);
    check(e6.code == ErrorCode::InvalidValue, "invalid texture format rejected");

    auto e7 = expectStepFail(R"(import { defineSystem } from "@haniya/engine"; defineSystem({ name: "g.s", run(ctx) { ctx.createMaterial({ alpha: "translucent" }); } });)", svc);
    check(e7.code == ErrorCode::InvalidValue, "invalid material alpha rejected");

    auto e8 = expectStepFail(R"(import { defineSystem } from "@haniya/engine"; defineSystem({ name: "g.s", run(ctx) { ctx.createMaterial({ metallic: NaN }); } });)", svc);
    check(e8.code == ErrorCode::InvalidValue, "material metallic NaN rejected");

    auto e9 = expectStepFail(R"(import { defineSystem, MeshInstance } from "@haniya/engine"; defineSystem({ name: "g.s", writes: [MeshInstance], run(ctx) {
      const m = ctx.createMesh({ positions: [0,0,0, 1,0,0, 0,1,0], indices: [0,1,2] });
      const mat = ctx.createMaterial({ unlit: true });
      ctx.add(ctx.spawn(), MeshInstance, { mesh: m, materials: [mat,mat,mat,mat,mat,mat,mat,mat,mat] });
    } });)", svc);
    check(e9.code == ErrorCode::OutOfRange, "materials > maxSlots rejected");

    auto e10 = expectStepFail(R"(import { defineSystem } from "@haniya/engine"; defineSystem({ name: "g.pub", phase: "Publish", run(ctx) { ctx.createMesh({ positions: [0,0,0, 1,0,0, 0,1,0], indices: [0,1,2] }); } });)", svc);
    check(e10.code == ErrorCode::Locked, "createMesh in Publish rejected");

    auto e11 = expectStepFail(R"(import { defineSystem } from "@haniya/engine"; defineSystem({ name: "g.s", run(ctx) { ctx.destroy(-9223372036854775808n); } });)", svc);
    check(e11.code == ErrorCode::StaleHandle, "INT64_MIN token rejected without UB");

    // i32 overflow rejected at defineComponent.
    {
        world::World w;
        world::Simulation sim(w);
        auto r = Host::load(sim, {{"main.js", R"(import { defineComponent, i32 } from "@haniya/engine"; defineComponent("g.Big", { x: i32(3000000000) });)"}}, "main.js");
        check(std::holds_alternative<Error>(r) && std::get<Error>(r).code == ErrorCode::InvalidValue, "i32 overflow rejected");
    }
    // Top-level unresolved await rejected.
    {
        world::World w;
        world::Simulation sim(w);
        auto r = Host::load(sim, {{"main.js", "await new Promise(() => {});"}}, "main.js");
        check(std::holds_alternative<Error>(r) && std::get<Error>(r).code == ErrorCode::Unsupported, "unresolved top-level await rejected");
    }
}

void testContentCloningLifetimeRingsAndReloadZeroLeak() {
    render::Resources res;
    world::World w;
    check(!render::install(w), "render install");
    world::Simulation sim(w);

    const std::string v1 = R"(
import { defineAsset, defineSystem, gen } from "@haniya/engine";
const base = gen.box({ width: 2, height: 1, depth: 1, lifetime: "load" }, { seed: 42n });
const a = defineAsset("boxA", base);
const b = defineAsset("boxB", base);
const poly = defineAsset("poly", gen.polygon({ rings: [[-1,-1, 1,-1, 1,1, -1,1]] }));
defineSystem({ name: "g.noop", run(ctx) {
  ctx.metric("hasA", ctx.mesh(a.key) > 0n ? 1 : 0);
  ctx.metric("hasB", ctx.mesh(b.key) > 0n ? 1 : 0);
  ctx.metric("hasP", ctx.mesh(poly.key) > 0n ? 1 : 0);
} });
)";
    auto host = ok(Host::load(sim, {{"main.js", v1}}, "main.js", {}, {&res}));
    check(!sim.start(), "start content leak test");
    ok(sim.step());
    check(host->metrics().at("hasA") == 1.0 && host->metrics().at("hasB") == 1.0 && host->metrics().at("hasP") == 1.0,
          "cloned intermediate node and rings polygon uploaded");
    check(host->describe().find("\"lifetime\":\"load\"") != std::string::npos, "second applyOpts preserves lifetime='load'");
    const auto statsBefore = res.stats();
    check(statsBefore.meshes == 3 && statsBefore.materials == 3, "initial 3 meshes + 3 materials");

    // 5 reloads changing geometry dimensions must NOT leak meshes, materials, or textures.
    for (int i = 1; i <= 5; ++i) {
        const std::string vi =
            "import { defineAsset, defineSystem, gen } from \"@haniya/engine\";\n"
            "const tiles = gen.checker({ width: 16, height: 16, tile: 4 }, { seed: " + std::to_string(i) + "n });\n"
            "defineAsset(\"boxA\", gen.paint(gen.box({ width: " + std::to_string(2 + i) + ", height: 1, depth: 1 }), tiles));\n"
            "defineSystem({ name: \"g.noop\", run() {} });\n";
        check(!host->reload({{"main.js", vi}}, "main.js"), "reload with changing geometry & texture");
        const auto s = res.stats();
        check(s.meshes == 1 && s.materials == 1 && s.textures == 1, "zero resource leak across reloads");
    }
    // Removing all generators frees all content resources.
    check(!host->reload({{"main.js", "import { defineSystem } from '@haniya/engine'; defineSystem({ name: 'g.noop', run() {} });"}}, "main.js"),
          "reload removing all generators");
    const auto emptyStats = res.stats();
    check(emptyStats.meshes == 0 && emptyStats.materials == 0 && emptyStats.textures == 0, "all unused resources released");
}

struct ForeignComp { int v = 0; };

void testAtomicReloadRollbackAndHostLifetime() {
    world::World w;
    check(!w.registerComponent<ForeignComp>("ext.Foreign"), "register non-script component");
    world::Simulation sim(w);
    const std::string v1 = R"(
import { defineComponent, defineSystem, f32 } from "@haniya/engine";
const C = defineComponent("g.C", { x: f32(1) });
let init = false;
defineSystem({ name: "g.s", reads: [C], writes: [C], run(ctx) {
  if (!init) { init = true; ctx.add(ctx.spawn(), C, { x: 7 }); }
  ctx.query([C], (q) => { if (q.count > 0) { q.C.x[0] += 1; ctx.metric("x", q.C.x[0]); } });
} });
)";
    auto host = ok(Host::load(sim, {{"main.js", v1}}, "main.js"));
    check(!sim.start(), "start atomic");
    ok(sim.step());
    ok(sim.step());
    check(host->metrics().at("x") == 8.0, "v1 metric");

    // Candidate migrates g.C AND collides with existing non-script component ext.Foreign.
    const std::string bad = R"(
import { defineComponent, defineSystem, f32 } from "@haniya/engine";
defineComponent("g.C", { x: f32(1), y: f32(2) });
defineComponent("ext.Foreign", { z: f32(0) });
defineSystem({ name: "g.s", run() {} });
)";
    auto err = host->reload({{"main.js", bad}}, "main.js");
    check(err.has_value() && err->code == ErrorCode::DuplicateComponent, "collision with non-script component rejected");
    // Old VM and old pool g.C must still be intact and step cleanly.
    ok(sim.step());
    check(host->metrics().at("x") == 9.0 && host->reloads() == 0, "atomic rollback preserved old VM and pool");

    // Destroying Host before Simulation must not crash or dangle observeCommits.
    host.reset();
    auto afterDestroy = sim.step();
    check(std::holds_alternative<Error>(afterDestroy) && std::get<Error>(afterDestroy).code == ErrorCode::Locked,
          "destroyed host returns world.locked cleanly");
}
}  // namespace

void runScriptEdgeTests() {
    testCoreSetAndRemove();
    testStrictBoundaryErrors();
    testContentCloningLifetimeRingsAndReloadZeroLeak();
    testAtomicReloadRollbackAndHostLifetime();
}
