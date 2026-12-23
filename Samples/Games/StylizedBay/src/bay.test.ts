import { Transform, Vec3, defineTest, type StepContext, type TestContext } from "@haniya/engine";
import { obstacle } from "./boat";
import { DOCK, ROCKS } from "./terrain";
import { Boat, Float, LANTERNS, Lantern, Stage, each, game } from "./world";
import { Menu } from "./menu";

const now = (ctx: StepContext) => game(ctx)!;
const wrap = (a: number) => Math.atan2(Math.sin(a), Math.cos(a));
const clear = (x: number, z: number, heading: number, far: number) => {
  for (let d = 1; d < far; d += 0.7) if (obstacle(x - Math.sin(heading) * d, z - Math.cos(heading) * d, 1.35)) return false;
  return true;
};

/** Steers like a player: the keys of the actions only, towards the goal and around what is in the way. */
function* sail(t: TestContext, to: Vec3, near: number, steps = 3600) {
  for (let i = 0; i < steps; i += 6) {
    const { state } = now(t.ctx), at = t.ctx.get(state.boat, Transform)!.position, boat = t.ctx.get(state.boat, Boat)!;
    const dx = to[0] - at[0], dz = to[2] - at[2], left = Math.hypot(dx, dz);
    if (left < near) return release(t);
    const straight = Math.atan2(-dx, -dz), far = Math.min(left, 13);
    let course = straight;
    for (let k = 0; k < 32; k++) {
      const tried = straight + (k % 2 ? 1 : -1) * Math.ceil(k / 2) * 0.18;
      if (clear(at[0], at[2], tried, far)) { course = tried; break; }
    }
    const off = wrap(course - boat.heading);
    t.hold("left", off > 0.06 ? 1 : 0);
    t.hold("right", off < -0.06 ? 1 : 0);
    t.hold("forward", Math.abs(off) > 1.1 ? 0.35 : 1);
    yield 6;
  }
  t.fail(`the boat reaches ${to.map(v => v.toFixed(0))}`);
}
const release = (t: TestContext) => { for (const a of ["left", "right", "forward"] as const) t.release(a); };

function drifting(ctx: StepContext): Vec3[] {
  const found: Vec3[] = [];
  each(ctx, Lantern, id => { if (ctx.get(id, Lantern)!.state === Float.Drifting) found.push(ctx.get(id, Transform)!.position); });
  return found;
}
const following = (ctx: StepContext) => { let n = 0; each(ctx, Lantern, id => { if (ctx.get(id, Lantern)!.state === Float.Following) n++; }); return n; };

function* begin(t: TestContext) {
  yield 60;
  t.equal(now(t.ctx).state.stage, Stage.Title, "it starts with the title");
  t.press("confirm");
  yield 2;
  t.equal(now(t.ctx).state.stage, Stage.Sailing, "Enter sets sail");
}

defineTest("a whole evening, from the title to the lit tower and once more", function* (t) {
  yield* begin(t);
  for (let caught = 1; caught <= LANTERNS; caught++) {
    const at = t.ctx.get(now(t.ctx).state.boat, Transform)!.position;
    const next = drifting(t.ctx).sort((a, b) => Vec3.distance(a, at) - Vec3.distance(b, at))[0];
    yield* sail(t, next, 2);
    yield 3;
    t.equal(following(t.ctx), caught, "every lantern sailed to follows the boat");
  }
  yield* sail(t, DOCK, 5);
  yield* t.until(ctx => now(ctx).state.delivered === LANTERNS, 600, "all lanterns fly to the lamp");
  yield* t.until(ctx => now(ctx).state.stage === Stage.Finale, 5, "the finale begins");
  yield* t.until(ctx => now(ctx).state.beam > 0.9, 600, "the beam is lit");
  yield* t.until(ctx => now(ctx).state.stage === Stage.Evening, 900, "the player may sail on");
  t.near(now(t.ctx).state.day, 0, 0.35, "it has become dusk");
  const best = now(t.ctx).state.best;
  t.press("again");
  yield 2;
  const { state } = now(t.ctx);
  t.equal([state.stage, state.delivered, drifting(t.ctx).length], [Stage.Sailing, 0, LANTERNS], "Enter starts over");
  t.equal(state.best, best, "the best time is kept");
});

defineTest("a rock costs the last lantern, and it can be fetched again", function* (t) {
  yield* begin(t);
  const at = t.ctx.get(now(t.ctx).state.boat, Transform)!.position;
  yield* sail(t, drifting(t.ctx).sort((a, b) => Vec3.distance(a, at) - Vec3.distance(b, at))[0], 2);
  yield 3;
  t.equal(following(t.ctx), 1);
  const [x, z, r] = ROCKS[3];
  yield* sail(t, [x - 9, 0, z - 6], 2.5);
  // Straight ahead, whatever is there.
  for (let i = 0; i < 400 && following(t.ctx); i++) {
    const { state } = now(t.ctx), here = t.ctx.get(state.boat, Transform)!.position, off = wrap(Math.atan2(here[0] - x, here[2] - z) - t.ctx.get(state.boat, Boat)!.heading);
    t.hold("left", off > 0.05 ? 1 : 0);
    t.hold("right", off < -0.05 ? 1 : 0);
    t.hold("forward");
    yield 1;
  }
  release(t);
  t.equal(following(t.ctx), 0, "the crash cut it loose");
  t.equal(drifting(t.ctx).length, LANTERNS, "it drifts again");
  t.ok(Vec3.distance(t.ctx.get(now(t.ctx).state.boat, Transform)!.position, [x, 0, z]) > r * 0.6, "the boat stays outside of the rock");
});

defineTest("the menu stops time and changes the picture and the keys", function* (t) {
  yield* begin(t);
  yield 30;
  t.press("menu");
  yield 2;
  const stopped = now(t.ctx).state;
  t.equal(stopped.paused, true);
  yield 60;
  t.equal(now(t.ctx).state.time, stopped.time, "the clock stands still");
  t.press("menuDown");
  yield 2;
  t.press("menuRight");
  yield 2;
  t.equal(t.ctx.get(now(t.ctx).id, Menu)!.antialias, 2, "MSAA instead of TAA");
  for (let i = 0; i < 3; i++) { t.press("menuDown"); yield 2; }
  t.press("confirm");
  yield 2;
  t.press("confirm");
  yield 2;
  t.press("key:KeyI");
  yield 3;
  t.equal(t.ctx.actionBindings("forward")[0], "key:KeyI", "I sails forward now");
  t.press("menu");
  yield 2;
  t.press("menu");
  yield 2;
  t.equal(now(t.ctx).state.paused, false);
  t.hold("key:KeyI");
  yield 60;
  t.ok(t.ctx.get(now(t.ctx).state.boat, Boat)!.speed > 1, "and the boat moves");
});
