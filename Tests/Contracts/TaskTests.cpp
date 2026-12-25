// Functions of defineTask: what goes in and comes out, what goes wrong, and that they run beside the game.
#include "GameUnderTest.hpp"
#include <chrono>
#include <iostream>
#include <map>
#include <thread>

using namespace haniya;
using namespace haniya::test;

namespace {
const char* values = R"js(import { SeededRng, defineComponent, defineSystem, defineTask, ext, f32, transfer } from "@haniya/engine";
const Counter = defineComponent("Counter", { n: f32() });
let calls = 0;
const Echo = defineTask("echo", (input) => input);
const Count = defineTask("count", () => ++calls);
const Fill = defineTask("fill", ({ size, seed }) => {
  const rng = new SeededRng(seed), out = new Float32Array(size);
  for (let i = 0; i < size; ++i) out[i] = rng.next();
  console.log("filled " + size);
  return transfer({ out }, [out]);
});
const Sum = defineTask("sum", ({ list }) => list.reduce((a, b) => a + b, 0));
class Point { constructor() { this.x = 1; } }
const Bad = defineTask("bad", (what) => {
  if (what === "throw") throw new RangeError("too steep");
  if (what === "function") return { deep: [1, { f: () => 1 }] };
  if (what === "class") return new Point();
  if (what === "promise") return Promise.resolve(1);
  if (what === "deep") { let v = null; for (let i = 0; i < 5000; ++i) v = [v]; return v; }
  if (what === "recursion") { const f = () => f() + 1; return f(); }
  if (what === "wide") return 1n << 70n;
});
const asked = {}, seen = new Set();
const shared = new Float64Array([1.5, 2.5, 3.5]), big = new Float32Array(100000).fill(1), small = new Uint8Array([1, 2, 3]);
defineSystem({ name: "tasks", run(ctx) {
  if (ctx.tick === 1n) {
    const ring = { name: "ring", und: undefined, no: null, neg: -0, nan: NaN, yes: true, list: [1, "zwei", , 4n, -5n, 2n ** 64n - 1n] };
    ring.self = ring;
    asked.ring = ctx.tasks.run(Echo, ring);
    asked.sets = ctx.tasks.run(Echo, { map: new Map([["a", { b: 1 }], [2, new Set([1, "x"])]]), text: "冒险 \u0000 \u{1F600}" });
    asked.views = ctx.tasks.run(Echo, { a: shared.subarray(1), b: shared, raw: small.buffer });
    asked.sum = ctx.tasks.run(Sum, transfer({ list: big }, [big]));
    asked.tiny = ctx.tasks.run(Sum, transfer({ list: small }, [small]));
    asked.fill = ctx.tasks.run(Fill, { size: 50000, seed: "x" });
    console.log(`moved ${big.length} ${small.length} kept ${shared.length}`);
    for (const what of ["throw", "function", "class", "promise", "deep", "recursion", "wide"]) asked[what] = ctx.tasks.run(Bad, what);
    for (const wrong of [() => 1, new Point(), { a: { "b c": Symbol("s") } }])
      try { ctx.tasks.run(Echo, wrong); console.log("ACCEPTED"); } catch (e) { console.log("refused " + e.__haniyaPath + " " + e.message); }
    try { ctx.tasks.run({ name: "echo" }, 1); console.log("ACCEPTED"); } catch (e) { console.log(e.message); }
    try { defineTask("late", () => 1); console.log("ACCEPTED"); } catch (e) { console.log(e.message); }
  }
  for (const [name, p] of Object.entries(asked)) if (p.state !== "waiting" && !seen.has(name)) {
    seen.add(name);
    if (p.state === "failed") { console.log(`${name} failed ${p.error.code} ${p.error.message}`); continue; }
    const v = p.value;
    if (name === "ring") console.log(`ring ${v.self === v} ${v !== asked} ${"und" in v} ${v.no} ${Object.is(v.neg, -0)} ${v.nan} ${v.yes} ${v.list.map((x) => typeof x + String(x))}`);
    else if (name === "sets") console.log(`sets ${v.map.get("a").b} ${[...v.map.get(2)]} ${v.text === "冒险 \u0000 \u{1F600}"}`);
    else if (name === "views") console.log(`views ${v.a.join()} ${v.b.join()} ${v.a.buffer === v.b.buffer} ${v.a instanceof Float64Array} ${v.raw.byteLength}`);
    else if (name === "fill") console.log(`fill ${v.out.length} ${v.out[0] === Math.fround(new SeededRng("x").next())}`);
    else console.log(`${name} done ${v}`);
  }
} });
)js";

void testValues(const fs::path& tmp) {
    Game game(tmp / "values", values, tmp / "user");
    check(!game.session->recordStart(), "records");
    const auto log = game.log(4);
    check(log.find("ACCEPTED") == log.npos, log);
    expect(log, "ring true true true null true NaN true number1,stringzwei,undefinedundefined,bigint4,bigint-5,bigint18446744073709551615");
    expect(log, "sets 1 1,x true");
    expect(log, "views 2.5,3.5 1.5,2.5,3.5 true true 3");
    expect(log, "moved 0 0 kept 3");
    expect(log, "sum done 100000");
    expect(log, "tiny done 6");
    expect(log, "filled 50000");
    expect(log, "fill 50000 true");
    expect(log, "throw failed failed dist/main.js:15:");
    expect(log, "too steep");
    expect(log, "the result of \"bad\".deep[1].f: is a function");
    expect(log, "is a Point, which would lose its methods");
    expect(log, "returns a promise");
    expect(log, "levels deep");
    expect(log, "recursion failed failed");
    expect(log, "must fit into 64 bits");
    expect(log, "refused the input of \"echo\" is a function");
    expect(log, "refused the input of \"echo\".a.b c a symbol");
    expect(log, "expected what defineTask returned");
    expect(log, "tasks are defined while modules load");

    const auto report = ok(game.session->verifyReplay(ok(world::decode(world::encode(ok(game.session->recordFinish()))))));
    check(report.matches() && !report.rebound(), "tasks run again and give the same");
}

// A replay gives a task the same chance, and finds the one whose result depends on the moment.
void testChance(const fs::path& tmp) {
    const auto replayed = [&](const char* folder, const std::string& result) {
        Game game(tmp / folder, R"js(import { defineSystem, defineTask } from "@haniya/engine";
const Dice = defineTask("dice", () => )js" + result + R"js();
defineSystem({ name: "a", run(ctx) { if (ctx.tick === 0n) ctx.tasks.run(Dice, undefined); } });)js", tmp / "user");
        check(!game.session->recordStart(), "records");
        (void)game.log(3);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));  // Windows can move its clock on in steps of 16 ms.
        return ok(game.session->verifyReplay(ok(game.session->recordFinish())));
    };
    const auto same = replayed("chance", "Math.random()");
    check(same.matches() && !same.rebound(), "Math.random in a task is the same in a replay");
    const auto report = replayed("clock", "Date.now()");
    check(report.rebound() && report.mismatches.front().name.starts_with("arrived@"), "the replay reports it");
}

const char* busy = R"js(import { defineSystem, defineTask } from "@haniya/engine";
const Work = defineTask("work", (n) => { let x = n; for (let i = 0; i < 3e6; ++i) x = (x * 1664525 + 1013904223) >>> 0; return x; });
const Endless = defineTask("endless", () => { for (;;); });
let started, endless, work;
defineSystem({ name: "a", run(ctx) {
  if (!started) {
    started = true;
    endless = ctx.tasks.run(Endless, undefined);
    work = Array.from({ length: 6 }, (_, i) => ctx.tasks.run(Work, i));
    work[5].cancel();
  }
  const done = work.filter((p) => p.state === "done").length;
  if (done === 5 && endless.state === "waiting") { console.log(`all at ${ctx.tick} ${work[5].error.code}`); endless.cancel(); console.log(endless.state); }
} });)js";

// Without waiting: steps go on while an endless task runs, and ending the game stops it.
void testBeside(const fs::path& tmp) {
    using Clock = std::chrono::steady_clock;
    const auto run = [&](const char* name, bool cancels) {
        Game game(tmp / name, busy, tmp / "user", false, R"(,"limits":{"taskThreads":3})");
        const auto begun = Clock::now();
        int steps = 0;
        while (game.session->host().log().empty() && Clock::now() - begun < std::chrono::seconds(60)) {
            ok(game.session->step());
            ++steps;
            if (!cancels && steps == 5) return;  // The game ends in the middle.
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        expect(game.session->host().log(), "cancelled\nfailed");
        check(steps > 5, "steps do not wait");
    };
    run("cancel", true);
    run("end", false);
}

void testReload(const fs::path& tmp) {
    const auto code = [](int n) {
        return "import { defineSystem, defineTask } from \"@haniya/engine\";\nconst T = defineTask(\"t\", () => " + std::to_string(n) +
               ");\nlet p; defineSystem({ name: \"a\", run(ctx) { if (!p) p = ctx.tasks.run(T, 0); else if (p.state === \"done\") { console.log(\"got \" + p.value); p = undefined; } } });";
    };
    Game game(tmp / "reload", code(1), tmp / "user");
    expect(game.log(3), "got 1");
    put(tmp / "reload/dist/main.js", code(2));
    check(!game.session->reload(), "reloads");
    expect(game.log(4), "got 2");
}

// Sounds made of samples, and what a mixer tells of them, which a replay takes from the recording.
void testSound(const fs::path& tmp) {
    const char* code = R"js(import { defineAsset, defineSystem, gen } from "@haniya/engine";
defineAsset("beep", () => gen.sound({ rate: 8000, samples: [0, 0.5, 0, -0.5] }));
let live;
defineSystem({ name: "a", run(ctx) {
  if (!live) {
    const made = ctx.createSound({ samples: new Float32Array(4800), channels: 2 });
    console.log("seconds " + made.seconds);
    ctx.playSound(made); made.release();
    live = ctx.createSoundStream({ rate: 1000 });
    ctx.playSound(live); ctx.playSound("beep");
    for (const wrong of [{ samples: [1, 2] }, { samples: new Float32Array([NaN]) }, { samples: new Float32Array(3), channels: 2 }, { samples: new Float32Array(0) }, { samples: new Float32Array(1), rate: 0 }, { samples: new Float32Array(1), channels: 3 }])
      try { ctx.createSound(wrong); console.log("ACCEPTED"); } catch (e) { console.log(e.__haniyaPath); }
  }
  console.log("queued " + live.queued);
  live.write(new Float32Array(100));
  if (live.queued > 0.35) console.log("full at " + ctx.tick);
} });)js";
    std::vector<script::SoundFeed> feeds;
    std::vector<std::string> order;
    std::map<std::uint64_t, std::size_t> left;
    Game game(tmp / "sound", code, tmp / "user", true, "", [&](runtime::HostCallbacks& c) {
        c.feedSound = [&](script::SoundFeed f) {
            order.push_back(std::to_string(int(f.kind)));
            if (f.kind == script::SoundFeed::Kind::Open) left[f.id] = 0;
            if (f.kind == script::SoundFeed::Kind::Write) left[f.id] += f.samples.size();
            if (f.kind == script::SoundFeed::Kind::Release) left.erase(f.id);
        };
        c.onAudioCue = [&](const systems::AudioCue&) { order.push_back("play"); };
        c.soundLevels = [&] {
            std::vector<std::pair<std::uint64_t, std::size_t>> out;
            for (auto& [id, frames] : left) out.emplace_back(id, frames -= std::min<std::size_t>(frames, 20));
            return out;
        };
    });
    check(!game.session->recordStart(), "records");
    const auto log = game.log(6);
    check(log.find("ACCEPTED") == log.npos, log);
    expect(log, "seconds 0.05\nsound.samples\nsound.samples[0]\nsound.samples\nsound.samples\nsound.rate\nsound.channels\nqueued 0\n");
    expect(log, "queued 0.08\nqueued 0.16\n");
    expect(log, "full at 4");
    std::string first;
    for (std::size_t i = 0; i < 7; ++i) first += order.at(i) + " ";
    check(first == "0 1 2 play play play 4 ", "in this order: " + first);
    const auto report = ok(game.session->verifyReplay(ok(world::decode(world::encode(ok(game.session->recordFinish()))))));
    check(report.matches() && !report.rebound(), "replays");
    check(!game.session->reload() && left.size() == 1, "the new modules have not begun");
    (void)game.log(1);
    check(left.size() == 1 && left.begin()->second < 200, "sounds of the old modules are gone");
}
}  // namespace

void testTasks(const fs::path& tmp) {
    testValues(tmp);
    testChance(tmp);
    testBeside(tmp);
    testReload(tmp);
    testSound(tmp);
}
