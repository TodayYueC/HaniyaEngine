#include <haniya/runtime/Session.hpp>
#include <haniya/render/Components.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <thread>

namespace {
using namespace haniya;
namespace fs = std::filesystem;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(std::string("RuntimeTests failed: ") + msg);
}
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r))
        throw std::runtime_error(std::string(base::codeName(e->code)) + " " + e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}

void writeFile(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << text;
}

void testManifestValidation(const fs::path& tmp) {
    const auto dir = tmp / "manifest";
    writeFile(dir / "dist/main.js", "import { defineSystem } from '@haniya/engine'; defineSystem({ name: 't.noop', run() {} });");

    // Bad format (isV2Project must inspect format == 2, not just extension)
    writeFile(dir / "bad_format.haniya", R"({"format":1,"id":"11111111111111111111111111111111","name":"X","entry":"dist/main.js"})");
    check(!runtime::isV2Project(dir / "bad_format.haniya"), "isV2Project rejects format != 2");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_format.haniya")), "rejects format != 2");

    // A bare file name is found in the current folder and still has a root.
    writeFile(dir / "project.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","entry":"dist/main.js"})");
    const auto before = fs::current_path();
    fs::current_path(dir);
    const auto bare = runtime::loadProject("project.haniya");
    const bool opens = std::holds_alternative<std::unique_ptr<runtime::Session>>(runtime::Session::open("project.haniya"));
    fs::current_path(before);
    check(std::holds_alternative<runtime::ProjectManifest>(bare) && !std::get<runtime::ProjectManifest>(bare).root.empty() && opens, "opens a bare file name");

    // Bad version / window field types
    writeFile(dir / "bad_ver.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","version":123,"entry":"dist/main.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_ver.haniya")), "rejects non-string version");
    writeFile(dir / "bad_win.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","window":{"width":"wide"},"entry":"dist/main.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_win.haniya")), "rejects non-int window.width");
    // A name nobody reads, at the top and inside window.
    for (const auto& [field, where] : {std::pair{R"("render":{"antialias":{"msaa":4}})", "render"}, std::pair{R"("window":{"widht":640})", "window.widht"}}) {
        writeFile(dir / "bad_name.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","entry":"dist/main.js",)" + std::string(field) + "}");
        const auto read = runtime::loadProject(dir / "bad_name.haniya");
        const auto* error = std::get_if<base::Error>(&read);
        check(error && error->path == where && error->message.starts_with("unknown setting; use "), "tells a field that does not exist");
    }
    writeFile(dir / "bad_ext.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","extensions":["../evil.dll"],"entry":"dist/main.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_ext.haniya")), "rejects escaping extension path");

    // Bad ID
    writeFile(dir / "bad_id.haniya", R"({"format":2,"id":"not-hex","name":"X","entry":"dist/main.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_id.haniya")), "rejects invalid ProjectId");

    // Escaping path
    writeFile(dir / "bad_path.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","entry":"../outside.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_path.haniya")), "rejects escaping entry");

    // Missing entry
    writeFile(dir / "missing.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","entry":"dist/nope.js"})");
    // The manifest alone is fine, so that tools can read it before the first build; the game does not open.
    check(std::holds_alternative<runtime::ProjectManifest>(runtime::loadProject(dir / "missing.haniya")), "reads a project that is not built yet");
    const auto unbuilt = runtime::Session::open(dir / "missing.haniya", 1);
    check(std::holds_alternative<base::Error>(unbuilt) && std::get<base::Error>(unbuilt).code == base::ErrorCode::MissingInput, "rejects missing entry");

    // Valid manifest (with extensions array)
    writeFile(dir / "project.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"Ok","entry":"dist/main.js","tickHz":60,"extensions":["Extensions/demo"]})");
    check(runtime::isV2Project(dir), "isV2Project accepts format == 2");
    auto m = ok(runtime::loadProject(dir));
    check(m.format == 2 && m.name == "Ok" && m.entry == "dist/main.js" && m.tickHz == 60 &&
          m.extensions.size() == 1 && m.extensions[0].path == "Extensions/demo", "valid manifest loaded");
}

void testInputFocusLossNoStickyKeys() {
    script::InputState in;
    in.keysDown[7] = 1;
    in.keysPressed[7] = 1;
    in.mouseDown[1] = 1;
    in.mouseDx = 12.0f;
    in.wheelY = 3.0f;
    in.text = "abc";
    in.clearOnFocusLost();
    check(!in.focused && in.keysDown[7] == 0 && in.keysPressed[7] == 0 && in.mouseDown[1] == 0 &&
          in.mouseDx == 0.0f && in.wheelY == 0.0f && in.text.empty(), "focus loss clears all held and transient input");
}

void testSessionAndReplayHeadless(const fs::path& tmp) {
    const auto dir = tmp / "headless";
    writeFile(dir / "project.haniya", R"({"format":2,"id":"22222222222222222222222222222222","name":"Headless","entry":"dist/main.js"})");
    writeFile(dir / "dist/main.js", R"(
import { defineComponent, defineSystem, f32 } from "@haniya/engine";
const Pos = defineComponent("h.Pos", { x: f32(0) });
let init = false;
defineSystem({
  name: "h.step", reads: [Pos], writes: [Pos],
  run(ctx) {
    if (!init) { init = true; ctx.add(ctx.spawn({ member: ["p"] }), Pos, { x: 1 }); }
    ctx.query([Pos], (q) => {
      for (let i = 0; i < q.count; i++) {
        q.Pos.x[i] += ctx.action("go") > 0 ? 5 : 1;
        ctx.metric("x", q.Pos.x[i]);
      }
    });
    if (ctx.action("go") > 0) ctx.playSound("beep", { gain: 0.8 });
  },
});
)");
    runtime::HostCallbacks keeps;
    keeps.keepSounds = true;
    auto session = ok(runtime::Session::open(dir, 99, std::move(keeps)));
    check(!session->recordStart(1), "recordStart");
    ok(session->step());
    check(!session->simulation().actions().queue(session->simulation().tick(), "go", 1.0f), "queue action");
    ok(session->step());
    const auto cues = session->drainAudio();
    check(cues.size() == 1 && cues[0].cue == "beep", "audio cue drained");
    auto silent = ok(runtime::Session::open(dir, 99));  // As in a released game, where nobody ever asks for them.
    ok(silent->step());
    check(!silent->simulation().actions().queue(silent->simulation().tick(), "go", 1.0f), "queue action");
    ok(silent->step());
    check(silent->drainAudio().empty(), "cues that nobody asked for are not kept");
    ok(session->step());
    auto rec = ok(session->recordFinish());
    const std::string encoded = world::encode(rec);
    auto decoded = ok(world::decode(encoded));
    auto rep = ok(session->verifyReplay(decoded));
    check(rep.matches() && !rep.rebound() && rep.compared == 3, "headless replay matches");

    // Names that no single Windows code page holds: the project's folder, its entry and what that imports.
    const auto named = tmp / fs::path(u8"\u6e2f\u53e3 \ud56d\uad6c");
    const auto utf8 = [](std::u8string_view text) { return std::string(text.begin(), text.end()); };
    writeFile(named / "project.haniya", utf8(u8R"({"format":2,"id":"22222222222222222222222222222223","name":"Named","entry":"dist/)" u8"\u5165\ud56d.js\"}"));
    writeFile(named / fs::path(u8"dist/\u5165\ud56d.js"), utf8(u8"import { defineSystem } from '@haniya/engine'; import { speed } from './\u5de5\u5177 \ub3c4\uad6c.js'; defineSystem({ name: 'n.run', run(ctx) { ctx.metric('speed', speed); } });"));
    writeFile(named / fs::path(u8"dist/\u5de5\u5177 \ub3c4\uad6c.js"), "export const speed = 3;");
    ok(ok(runtime::Session::open(named, 1))->step());

    // Keyboard & mouse InputState changes across ticks must replay identically.
    const auto kdir = tmp / "input_replay";
    writeFile(kdir / "project.haniya", R"({"format":2,"id":"33333333333333333333333333333333","name":"KeyReplay","entry":"dist/main.js"})");
    writeFile(kdir / "dist/main.js", R"(
import { defineComponent, defineSystem, f32 } from "@haniya/engine";
const K = defineComponent("k.State", { x: f32(0), clicks: f32(0) });
let init = false;
defineSystem({
  name: "k.step", reads: [K], writes: [K],
  run(ctx) {
    if (!init) { init = true; ctx.add(ctx.spawn(), K, { x: 0, clicks: 0 }); }
    ctx.query([K], (q) => {
      for (let i = 0; i < q.count; i++) {
        if (ctx.input.keyDown(7)) q.State.x[i] += 10;
        if (ctx.input.mousePressed(1)) q.State.clicks[i] += 1;
      }
    });
  },
});
)");
    auto ks = ok(runtime::Session::open(kdir, 17));
    check(!ks->recordStart(1), "ks recordStart");
    ok(ks->step());
    script::InputState kin;
    kin.keysDown[7] = 1; kin.keysPressed[7] = 1; kin.mouseDown[1] = 1; kin.mousePressed[1] = 1; kin.mouseX = 42.5f;
    ks->setInput(kin);
    ok(ks->step());
    kin.beginStep();
    ks->setInput(kin);
    ok(ks->step());
    auto krec = ok(ks->recordFinish());
    auto kdec = ok(world::decode(world::encode(krec)));
    auto krep = ok(ks->verifyReplay(kdec));
    check(krep.matches() && !krep.rebound() && krep.compared == 3, "keyboard/mouse input replay matches");

    // Verify replay isolates callbacks and runs replayCb.updateLabels via afterStep without touching live callbacks.
    int liveUpdates = 0, replayUpdates = 0;
    runtime::HostCallbacks liveCb;
    liveCb.updateLabels = [&](world::World&) -> world::Status {
        ++liveUpdates;
        return {};
    };
    auto s2 = ok(runtime::Session::open(dir, 99, std::move(liveCb)));
    check(!s2->recordStart(1), "s2 recordStart");
    ok(s2->step());
    ok(s2->step());
    check(liveUpdates == 2, "live updateLabels called per step");
    auto rec2 = ok(s2->recordFinish());
    runtime::HostCallbacks replayCb;
    replayCb.updateLabels = [&](world::World&) -> world::Status {
        ++replayUpdates;
        return {};
    };
    auto rep2 = ok(s2->verifyReplay(rec2, std::move(replayCb)));
    check(rep2.matches() && !rep2.rebound() && rep2.compared == 2, "isolated callback replay matches");
    check(liveUpdates == 2 && replayUpdates == 2, "replay invokes replayCb only, never liveCb");
    ok(s2->step());
    check(liveUpdates == 3, "live session steps cleanly after replay");
}

void testProjectLimits(const fs::path& tmp) {
    const auto dir = tmp / "limits";
    const auto manifest = [&](const std::string& extra) {
        writeFile(dir / "project.haniya", R"({"format":2,"id":"44444444444444444444444444444444","name":"L","entry":"dist/main.js")" + extra + "}");
        return runtime::loadProject(dir);
    };
    writeFile(dir / "dist/main.js", "import { defineSystem } from '@haniya/engine'; defineSystem({ name: 't.big', run(ctx) { ctx.createTexture({ width: 1024, height: 1024, format: 'rgba8', pixels: new Uint8Array(4194304) }); } });");
    const auto plain = ok(manifest(""));
    check(runtime::scriptBudget(plain.limits).memory >= (std::size_t(1) << 30) && plain.limits.voices >= 128, "generous defaults");
    check(runtime::resourceLimits(plain.limits, {}).bytes >= (std::size_t(1) << 30), "resources scale with the machine");
    runtime::DeviceLimits small;
    small.textureSize = 4096;
    small.memory = std::uint64_t(2) << 30;
    const auto chosen = runtime::resourceLimits(plain.limits, small);
    check(chosen.textureSize == 4096 && chosen.bytes <= (std::size_t(3) << 29), "device decides");

    const auto tuned = ok(manifest(R"(,"tickHz":1000,"window":{"vsync":false,"maxFps":240,"fullscreen":true},
        "limits":{"scriptMemoryMiB":64,"scriptStackKiB":2048,"scriptLoadMegaOps":7,"scriptStepMegaOps":5,"resourceMemoryMiB":2,"voices":512})"));
    const auto budget = runtime::scriptBudget(tuned.limits);
    check(tuned.tickHz == 1000 && !tuned.window.vsync && tuned.window.maxFps == 240 && tuned.window.fullscreen, "window settings");
    check(budget.memory == (64u << 20) && budget.maxStack == (2u << 20) && budget.loadInterrupts == 700 && budget.interrupts == 500 &&
          tuned.limits.voices == 512, "project limits reach the runtime");
    auto session = ok(runtime::Session::open(dir, 1));
    auto failed = session->step();
    const auto* err = std::get_if<base::Error>(&failed);
    check(err && err->message.find("limits.resourceMemoryMiB") != std::string::npos, "the error names the setting");

    for (const char* bad : {R"(,"limits":{"scriptMemory":1})", R"(,"limits":{"voices":0})", R"(,"limits":{"voices":1.5})", R"(,"limits":[])",
                            R"(,"tickHz":1001)", R"(,"window":{"vsync":"yes"})", R"(,"window":{"maxFps":-1})"})
        check(std::holds_alternative<base::Error>(manifest(bad)), bad);
}

// Math.random and the clock are what they were, wherever a game uses them; tests do not get in between.
void testChanceAndClock(const fs::path& tmp) {
    const auto dir = tmp / "chance";
    writeFile(dir / "project.haniya", R"({"format":2,"id":"66666666666666666666666666666666","name":"Chance","entry":"dist/main.js"})");
    writeFile(dir / "dist/main.js", R"js(
        import { Transform, defineSystem, defineTask } from "@haniya/engine";
        const began = [Math.random(), Date.now() % 1e6, performance.now() * 1000];
        const roll = defineTask("roll", (n) => Array.from({ length: n }, () => Math.random()));
        let e, task, rolled = 0; const seen = new Set();
        defineSystem({ name: "main", writes: [Transform], run(ctx) {
            if (!e) { e = ctx.spawn(); task = [1, 2, 3].map(n => ctx.tasks.run(roll, n)); }
            for (const t of task) if (t.state === "done" && !seen.has(t)) { seen.add(t); rolled += t.value.reduce((a, b) => a + b, 0); }
            const now = [Math.random() + rolled * 10, new Date().getTime() % 1e6 + new Date(5).getTime(), performance.now() * 1000];
            ctx.setTransform(e, { position: now, scale: began.map(v => v + 1) });
        } });
    )js");
    writeFile(dir / "dist/look.test.js", R"js(
        import { defineTest } from "@haniya/engine";
        defineTest("looks", function* (t) { for (;;) { Math.random(); Date.now(); yield; } });
    )js");
    const auto play = [&](std::uint64_t seed, bool tested) {
        runtime::HostCallbacks callbacks;
        callbacks.tests = tested;
        callbacks.waitForRequests = true;
        auto s = ok(runtime::Session::open(dir, seed, std::move(callbacks)));
        check(!s->recordStart(1), "recording starts");
        for (int i = 0; i < 20; ++i) {
            if (tested) (void)ok(s->host().resumeTest(0, "null", i == 0));
            (void)ok(s->step());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return s;
    };
    const auto chance = [](runtime::Session& s) {
        float x = 0;
        (void)s.world().each<const world::Transform>([&](world::EntityHandle, const world::Transform& t) { x = t.position.x; });
        return x;
    };
    auto a = play(3, false);
    check(chance(*a) > 1, "the tasks are done");
    auto b = play(3, true), c = play(4, false);
    check(chance(*a) == chance(*b) && chance(*a) != chance(*c), "the seed decides Math.random");
    for (auto* s : {a.get(), b.get(), c.get()}) {
        const auto report = ok(s->verifyReplay(ok(world::decode(world::encode(ok(s->recordFinish()))))));
        check(report.matches() && report.compared == 20, "random numbers and the clock replay");
    }
}

// Controllers, touch and window state reach the script the same way live and in a replay.
void testNewInputReplay(const fs::path& tmp) {
    const auto dir = tmp / "pad_replay";
    writeFile(dir / "project.haniya", R"({"format":2,"id":"55555555555555555555555555555555","name":"PadReplay","entry":"dist/main.js"})");
    writeFile(dir / "dist/main.js", R"(
import { defineComponent, defineSystem, f32 } from "@haniya/engine";
const P = defineComponent("p.State", { x: f32(0), t: f32(0) });
defineSystem({
  name: "p.step", reads: [P], writes: [P],
  run(ctx) {
    if (ctx.tick === 0n) ctx.add(ctx.spawn(), P, {});
    ctx.setAtmosphere({ exposure: 1 });
    ctx.setWindow({ mouseLocked: true });
    ctx.setBus("music", { gain: 0.5 });
    ctx.query([P], (q) => {
      for (const pad of ctx.input.gamepads) {
        const [x] = pad.stick("left");
        q.State.x[0] += x + (pad.pressed("south") ? 100 : 0) + pad.index * 1000 + pad.name.length;
        if (pad.pressed("south")) ctx.rumble(pad.index, { high: 1, seconds: 0.1 });
      }
      for (const t of ctx.input.touches) q.State.t[0] += t.x * t.pressure + (t.phase === "ended" ? 0.5 : 0) + (ctx.input.mouseLocked ? 7 : 0);
    });
  },
});
)");
    runtime::HostCallbacks live;
    live.keepSounds = true;
    int asked = 0, shaken = 0;
    live.setAtmosphere = [](const auto&) -> world::Status { return {}; };
    live.setWindow = [&](const auto&) -> world::Status { ++asked; return {}; };
    live.rumble = [&](const auto&) -> world::Status { ++shaken; return {}; };
    auto s = ok(runtime::Session::open(dir, 5, std::move(live)));
    check(!s->recordStart(1), "record");
    ok(s->step());
    script::InputState in;
    in.gamepads.resize(3);
    in.gamepads[2] = {true, "Pad;=,\xE5\x90\x8D", {.75f, 0, 0, 0, 0, .3f}, 1, 1, 0};
    in.touches.push_back({123456789012ull, 1.5f, 2, 0, 0, .25f, script::TouchState::Phase::Began});
    in.mouseLocked = in.fullscreen = true;
    for (int i = 0; i < 3; ++i) {
        s->setInput(in);
        ok(s->step());
        in.beginStep();
        if (i == 0) in.touches[0].phase = script::TouchState::Phase::Ended;
    }
    check(in.touches.empty(), "an ended touch is reported once");
    const auto recording = ok(world::decode(world::encode(ok(s->recordFinish()))));
    const auto report = ok(s->verifyReplay(recording));
    check(report.matches() && !report.rebound() && report.compared == 4, "controller and touch replay matches");
    check(asked == 4 && shaken == 1, "replay does not touch the live window");
    check(s->drainSoundControls().size() == 4, "sound controls are observable");
}

// Render settings are checked where the script sets them, and neither they nor pictures between steps
// touch the simulation.
void testRenderSettings(const fs::path& tmp) {
    const auto dir = tmp / "settings";
    writeFile(dir / "project.haniya", R"({"format":2,"id":"55555555555555555555555555555556","name":"Settings","entry":"dist/main.js"})");
    writeFile(dir / "dist/main.js", R"(
import { defineSystem, MeshInstance, Transform } from "@haniya/engine";
let id = 0n;
const refused = (ctx, settings, text) => {
  try { ctx.setRenderSettings(settings); } catch (e) { if ((e.__haniyaPath + e.message).includes(text)) return 1; throw e; }
  return 0;
};
defineSystem({
  name: "s.step", reads: [Transform], writes: [Transform, MeshInstance],
  run(ctx) {
    if (ctx.tick === 0n) {
      const mesh = ctx.createMesh({ positions: [0, 0, 0, 1, 0, 0, 0, 1, 0], indices: [0, 1, 2] });
      id = ctx.spawn();
      ctx.add(id, MeshInstance, { mesh, material: ctx.createMaterial({}) });
      ctx.metric("refused",
        refused(ctx, { antialias: { msaa: 3 } }, "this GPU has 1, 2, 4") + refused(ctx, { antialias: { msaa: 16 } }, "msaa") +
        refused(ctx, { shadows: { cascades: 8, resolution: 4096 } }, "16384") + refused(ctx, { renderScale: 0 }, "renderScale") + refused(ctx, { levelOfDetail: -1 }, "levelOfDetail") +
        refused(ctx, { shadow: {} }, "unknown setting") + refused(ctx, { antialias: { taa: 1 } }, "boolean") +
        refused(ctx, { ambient: [1, 2] }, "ambient") + refused(ctx, 4, "null for the defaults"));
      ctx.setRenderSettings({ antialias: { msaa: 2, taa: true }, renderScale: 0.75, levelOfDetail: 0, ambient: [0.1, 0.2, 0.3],
                              shadows: { distance: 20, cascades: 2, resolution: 2048, bias: 0.001 }, interpolate: false });
    }
    if (ctx.tick === 2n) ctx.setRenderSettings(null);
    ctx.metric("msaa", ctx.input.msaa.length);
    ctx.setTransform(id, { position: [Number(ctx.tick) * 10, 0, 0] });
    if (ctx.tick === 3n) ctx.skipInterpolation(id);
  },
});
)");
    std::vector<script::RenderSettings> seen;
    runtime::HostCallbacks live;
    live.device.sampleCounts = 1 | 2 | 4;
    live.interpolation = true;
    live.setRenderSettings = [&](const auto& s) -> world::Status { seen.push_back(s); return {}; };
    auto s = ok(runtime::Session::open(dir, 5, std::move(live)));
    auto in = s->input();
    in.system.sampleCounts = {1, 2, 4};
    s->setInput(in);
    check(!s->recordStart(1), "record");
    const auto x = [&](std::uint64_t n, float alpha) { return ok(s->extract(n, alpha))->items[0].world.origin.x; };
    for (int i = 0; i < 3; ++i) ok(s->step());
    check(s->host().metrics().at("refused") == 9 && s->host().metrics().at("msaa") == 3, "bad settings refused");
    check(seen.size() == 2 && seen[0].msaa == 2 && seen[0].taa && !seen[0].fxaa && seen[0].renderScale == .75f && seen[0].levelOfDetail == 0 && seen[0].ambient.y == .2f &&
          seen[0].shadows.distance == 20 && seen[0].shadows.cascades == 2 && seen[0].shadows.resolution == 2048 && seen[0].shadows.bias == .001f &&
          seen[0].shadows.normalBias == 1.5f && !seen[0].interpolate, "settings arrive");
    check(seen[1].msaa == 1 && !seen[1].taa && seen[1].renderScale == 1 && seen[1].levelOfDetail == 1 && seen[1].interpolate, "null restores the defaults");
    check(x(1, .25f) == 12.5f && x(2, 1) == 20, "between steps");
    ok(s->step());
    check(x(3, .25f) == 30, "a skipped move is shown at once");
    const auto report = ok(s->verifyReplay(ok(world::decode(world::encode(ok(s->recordFinish()))))));
    check(report.matches() && !report.rebound() && report.compared == 4, "settings and pictures leave the replay alone");
}

void testCanvasScissorCpuPickAndIncremental() {
    render::Resources res;
    world::World w;
    check(!render::install(w), "install render");

    render::MeshData quad;
    quad.positions = {{-10, -5, 0}, {10, -5, 0}, {10, 5, 0}, {-10, 5, 0}};
    quad.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    quad.indices = {0, 1, 2, 0, 2, 3};
    render::MaterialData mat;
    mat.unlit = true;
    auto tx = res.begin();
    auto mh = ok(tx.mesh(quad, "q"));
    auto math = ok(tx.material(mat, "m"));
    check(!tx.commit(), "commit");

    auto cam = ok(w.create());
    check(!w.setTransform(cam, {{0, 0, 10}, {}, {1, 1, 1}}), "cam tr");
    render::Lens lens;
    lens.orthographic = true;
    lens.height = 20;
    check(!w.add(cam, lens), "add lens");

    auto item = ok(w.create());
    check(!w.setTransform(item, {{0, 0, 0}, {}, {1, 1, 1}}), "item tr");
    render::Canvas c{0, 1, true, {0.0f, 0.0f, 0.5f, 1.0f}};
    check(!w.add(item, c), "add canvas");
    render::MeshInstance mi;
    mi.mesh = mh;
    mi.materials[0] = math;
    check(!w.add(item, mi), "add mesh instance");

    render::FrameExtractor extractor;
    auto f1 = ok(extractor.extract(w, res, 1));
    // Left half (x = -0.25 -> u = 0.375) hits; right half (x = +0.25 -> u = 0.625) is clipped!
    check(std::holds_alternative<render::Hit>(f1->pick(0, -0.25f, 0.0f, 1.0f)), "inside scissor hits");
    check(std::holds_alternative<base::Error>(f1->pick(0, 0.25f, 0.0f, 1.0f)), "outside scissor clipped");

    // Incremental update when scissor widens to full viewport.
    w.find<render::Canvas>(item)->scissor = {0.0f, 0.0f, 1.0f, 1.0f};
    auto f2 = ok(extractor.extract(w, res, 2));
    check(std::holds_alternative<render::Hit>(f2->pick(0, 0.25f, 0.0f, 1.0f)), "widened scissor hits");
}
}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc >= 3 && std::string_view(argv[1]) == "--dump-dts") {
            auto dts = runtime::Session::dumpDts(argv[2]);
            if (auto* e = std::get_if<base::Error>(&dts)) {
                std::cerr << base::codeName(e->code) << " " << e->path << ": " << e->message << "\n";
                return 1;
            }
            const auto& text = std::get<std::string>(dts);
            if (argc >= 4) {
                std::ofstream out(argv[3], std::ios::binary);
                if (!out) { std::cerr << "cannot write " << argv[3] << "\n"; return 1; }
                out << text;
            } else {
                std::cout << text;
            }
            return 0;
        }
        const auto tmp = fs::temp_directory_path() / "haniya-runtime-tests";
        fs::remove_all(tmp);
        testManifestValidation(tmp);
        testInputFocusLossNoStickyKeys();
        testSessionAndReplayHeadless(tmp);
        testProjectLimits(tmp);
        testNewInputReplay(tmp);
        testChanceAndClock(tmp);
        testRenderSettings(tmp);
        testCanvasScissorCpuPickAndIncremental();
        fs::remove_all(tmp);
        std::cout << "RuntimeTests: all passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
