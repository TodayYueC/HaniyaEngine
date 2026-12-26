// Plays the whole game with the keys that players have: walks, jumps over what is in the way, throws at what lives there.
import { defineTest, type TestContext } from "@haniya/engine";
import { hero } from "./hero";
import { progress } from "./save";
import { game } from "./state";
import { all, cell, solid, world, type Being } from "./world";

type Walk = Generator<number, void, unknown>;
const danger = (x: number, y: number) => cell(x, y)?.kind === "hurts";
const stands = (x: number, y: number) => solid(x, y) || cell(x, y)?.kind === "plank" || cell(x, y)?.kind === "slope";

/** Goes to a place on its own: along the ground, over gaps and steps, and throws at what comes. */
function* walk(t: TestContext, to: number, steps = 900, near = 0.35): Walk {
  const here = world;
  let stuck = 0, last = 0, jumping = 0;
  for (let i = 0; i < steps; i++) {
    const h = hero;
    if (world !== here) { done(t); return; }  // Through the gate.
    if (!h || game.stage !== "playing") { t.release("left"); t.release("right"); yield 1; continue; }
    const dir = to > h.x ? 1 : -1;
    if (Math.abs(to - h.x) < near && h.ground !== null) { t.release("left"); t.release("right"); t.release("jump"); return; }
    const foe = [...all("shade"), ...all("crawler"), ...all("bat")].find((f) => (f.x - h.x) * dir > 0 && (f.x - h.x) * dir < 5.5 && Math.abs(f.y - h.y) < 1.3);
    const wait = foe && (foe.x - h.x) * dir < 2.6 && h.ground !== null;
    t.release(dir > 0 ? "left" : "right");
    if (wait) t.release(dir > 0 ? "right" : "left"); else t.hold(dir > 0 ? "right" : "left");
    if (foe && h.cool <= 0 && h.ground !== null) t.press("throw");
    stuck = Math.abs(h.x - last) < 0.01 ? stuck + 1 : 0; last = h.x;
    const feet = h.y - 0.6, wall = solid(h.x + dir * 0.75, h.y + 0.1), lift = h.ground !== null && all("platform").some((p) => p.e === h.ground);
    const gap = h.ground !== null && !lift && !stands(h.x + dir * 0.55, feet) && (danger(h.x + dir * 0.9, feet) || danger(h.x + dir * 0.9, feet - 1) || danger(h.x + dir * 0.9, feet - 2) || !stands(h.x + dir * 0.6, feet - 1));
    if (h.ground !== null && !wait && (wall || gap || stuck > 20)) { t.hold("jump"); jumping = 16; }
    else if (--jumping <= 0) t.release("jump");
    yield 1;
  }
  t.fail(`never came to ${to}: ${JSON.stringify(world?.beings.filter((b) => ["door", "plate", "crate"].includes(b.kind)).map((b) => [b.kind, b.on, +b.x.toFixed(2), +b.y.toFixed(2)]))} ground ${hero?.ground} at ${hero?.x.toFixed(1)}, ${hero?.y.toFixed(1)} of cave ${world?.number}, ${game.stage}, ${hero?.health} hearts`);
}
const done = (t: TestContext) => { for (const a of ["left", "right", "jump", "down"] as const) t.release(a); };
/** Waits for a lift to be as wanted. */
function* lift(t: TestContext, n: number, ok: (x: number, y: number, vx: number) => boolean): Walk {
  done(t);
  for (let i = 0; i < 700; i++) { const p = all("platform")[n]!; if (ok(p.x, p.y, p.vx)) return; yield 1; }
  t.fail(`lift ${n} never came`);
}
function* begin(t: TestContext): Walk {
  while (!progress.ready || game.since < 0.5) yield 1;
  t.press("confirm");
  while (!world?.ready || game.dark > 0) yield 1;
}
function* through(t: TestContext, n: number): Walk {
  for (let i = 0; i < 300 && !(world?.number === n && world.ready && game.dark === 0); i++) yield 1;
  t.equal(world?.number, n, "the next cave");
}

/** Jumps, and lands at a place. */
function* hop(t: TestContext, to: number, tries = 4): Walk {
  const from = hero!.y;
  for (let n = 0; n < tries; n++) {
    done(t); yield 2;
    t.hold("jump");
    for (let i = 0; i < 70; i++) {
      const dx = to - hero!.x;
      t.release(dx > 0 ? "left" : "right");
      if (Math.abs(dx) > 0.25) t.hold(dx > 0 ? "right" : "left"); else { t.release("left"); t.release("right"); }
      if (i === 24) t.release("jump");
      yield 1;
      if (i > 5 && hero!.ground !== null) break;
    }
    done(t);
    if (hero!.y > from + 1 || Math.abs(hero!.x - to) < 1) return;
  }
  t.fail(`no jump to ${to} from ${hero!.x.toFixed(1)}, ${hero!.y.toFixed(1)}`);
}

/** One step of the fight in the last cave: lamps first, then the one who fears them. */
function fight(t: TestContext, boss: Being): void {
  const h = hero!, stands = h.ground !== null;
  let to = h.x, jump = !stands && h.vy > 0, down = false;
  if (game.stage !== "playing") { done(t); return; }
  if (boss.state === "fall") {
    to = boss.x;
    down = h.y > 4.5;
    if (Math.abs(boss.x - h.x) < 4 && boss.since > 0.6 && h.y < 5) t.press("throw");
  } else {
    const dark = all("lantern").filter((l) => !l.on && l.x > 40).sort((a, b) => b.y - a.y)[0];
    if (dark && dark.y > 6 && h.y < 7.5) {  // Up over two planks.
      to = h.y < 4.8 && stands ? 44.2 : h.y > 5 ? 46.2 : 44.2;
      jump ||= stands && (h.y > 5 || Math.abs(h.x - to) < 0.6);
    } else if (dark) { to = dark.x; down = dark.y < 6 && h.y > 4.8; }
  }
  t.release(to > h.x ? "left" : "right");
  if (Math.abs(to - h.x) > 0.3) t.hold(to > h.x ? "right" : "left"); else { t.release("left"); t.release("right"); }
  if (down) { t.hold("down"); if (stands) t.press("jump"); } else { t.release("down"); if (jump) t.hold("jump"); else t.release("jump"); }
}

defineTest("a crate opens the first door", function* (t) {
  yield* begin(t); yield* walk(t, 38); yield* walk(t, 41.5);
  t.hold("right"); yield* t.until(() => all("crate")[0]!.on, 700, "the crate is on the plate"); t.release("right"); yield 90;
  t.ok(all("door")[0]!.on, "the door is open");
});

defineTest("from the title to the end", { maxSteps: 40000 }, function* (t) {
  yield* begin(t);
  yield* walk(t, 38);
  const crate = all("crate")[0]!;
  t.near([crate.x, crate.y], [44.5, 3.5], 0.1);
  yield* walk(t, 41.5);
  t.hold("right");
  yield* t.until(() => crate.on, 700, "the crate is on the plate");
  t.release("right");
  yield 90;
  t.ok(all("door")[0]!.on, "the door is open");
  yield* walk(t, 60.5); yield* walk(t, 65); yield* hop(t, 65.5); yield* walk(t, 91.5); yield* walk(t, 97.5);
  yield* through(t, 1);

  yield* walk(t, 9);
  yield* walk(t, 17.5);
  yield* lift(t, 0, (x, _, vx) => x < 19.6 && vx >= 0);
  yield* hop(t, 19); yield* lift(t, 0, (x) => x > 26.2);
  yield* hop(t, 30.4); yield* lift(t, 1, (_, y) => y > 5.2);
  yield* hop(t, 33.5); yield* walk(t, 37.5); yield* walk(t, 42.5);
  yield* lift(t, 2, (x, _, vx) => x < 46.2 && vx >= 0);
  yield* hop(t, 46); yield* lift(t, 2, (x) => x > 49.7);
  yield* hop(t, 53); yield* walk(t, 57);
  yield* walk(t, 60.6); yield* walk(t, 62);
  t.hold("right");
  yield* t.until(() => all("crate")[0]!.on, 800, "the second crate is on its plate");
  t.release("right"); yield 90;
  yield* walk(t, 81.5); yield* walk(t, 113.5); yield* walk(t, 117.5);
  yield* through(t, 2);

  yield* walk(t, 21.5);
  yield* hop(t, 23.5);
  yield* walk(t, 44);
  const boss = all("boss")[0]!;
  t.equal(boss.state, "wake", "The Hush wakes");
  for (let i = 0; i < 9000 && boss.health > 0; i++) { fight(t, boss); yield 1; }
  done(t);
  t.equal(boss.health, 0, `after ${progress.journey!.falls} falls:` + "The Hush is gone");
  yield* t.until(() => game.stage === "end", 1200, "the end");
  t.ok(progress.journey!.done, "it is written down");
  yield 120;
  t.press("confirm");
  yield* t.until(() => game.stage === "title" && world!.ready, 120, "back at the title");
});
