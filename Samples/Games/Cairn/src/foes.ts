// The frozen: they stand until somebody comes, walk around each other, and take turns to strike.
import { Vec3, type StepContext } from "@haniya/engine";
import { physics } from "@haniya/physics-jolt";
import { Agent, nav } from "@haniya/navigation-recast";
import { act, alive, along, appear, before, hurt, look, over, rest, there, vanish, type Fighter } from "./fighters";
import { burst } from "./effects";
import type { Spot } from "./land";
import { ice } from "./shots";
import { play } from "./sounds";
import { ahead, flat, game, journey, turnTo } from "./state";
import { world, type Foe } from "./world";
import { wardenStep } from "./warden";

export function newFoe(ctx: StepContext, spot: Spot, n: number): Foe {
  const f = appear(ctx, spot.kind, [...spot.at], spot.turn ?? 0, world!.scene.root);
  return { f, spot: { at: spot.at, turn: spot.turn ?? 0, group: spot.group ?? `${n}`, wake: spot.wake ?? 11 }, awake: false, mind: spot.kind === "warden" ? "sleep" : "wait", wait: 0, next: 0, blow: 0, phase: 1, told: 0, pain: 0 };
}
export function wake(ctx: StepContext, group: string): void {
  for (const o of world!.foes) if (o.spot.group === group && !o.awake && alive(o.f)) { o.awake = true; o.mind = "chase"; o.wait = 0.2 + ctx.random("foes") * 0.5; play(ctx, "shatter", o.f.at, 0.6); burst(ctx, "frost", [o.f.at[0], o.f.at[1] + 1.1, o.f.at[2]], 18, 2.6); }
}
/** How many may strike at the same time. */
const striking = (): number => world!.foes.filter((o) => o.mind === "strike" && alive(o.f)).length;

export function foesStep(ctx: StepContext, dt: number): void {
  const w = world!, h = w.hero, free = game.stage === "playing" && alive(h);
  for (const o of [...w.foes]) {
    const { f } = o;
    f.go = [0, 0, 0];
    if (!there(ctx, f)) continue;
    if (alive(f) && f.at[1] < w.place.floor) { f.health = 0; act(f, "Die"); }  // Pushed over an edge.
    if (!alive(f)) {
      if (o.mind !== "dead") { o.mind = "dead"; journey().embers += f.nature.embers; journey().felled++; play(ctx, "gone", f.at); play(ctx, "soul", undefined, 0.7); if (f.kind !== "warden") nav.stop(ctx, f.root); }
      if (f.time < 1.4 && f.time > 0.5) burst(ctx, "soul", [f.at[0], f.at[1] + 0.3, f.at[2]], 1, 1.1, [0, 0.5, 0], 0.6);
      if (f.gone >= 1) { w.foes.splice(w.foes.indexOf(o), 1); vanish(ctx, f); }
      continue;
    }
    if (f.kind === "warden") { wardenStep(ctx, o, dt); continue; }
    const far = flat(h.at, f.at);
    f.cold = o.awake ? 0 : 0.35;
    if (!o.awake) {
      if (free && far < o.spot.wake && Math.abs(h.at[1] - f.at[1]) < 5 && clear(f, h) || f.health < f.most) wake(ctx, o.spot.group);
      continue;
    }
    o.wait -= dt; o.next -= dt;
    if (f.act === "Hurt") { if (over(f)) { rest(f); o.mind = "chase"; o.wait = 0.15; } continue; }
    if (o.mind === "strike") { strike(ctx, o, h); continue; }
    if (!free) { walk(ctx, o, [...o.spot.at], f.nature.walk); continue; }
    if (o.wait > 0) { look(f, h.at, 5, dt); continue; }
    const shoots = f.kind === "slinger", reach = shoots ? 13 : f.kind === "brute" ? 2.9 : 2.1, sees = far < reach && Math.abs(h.at[1] - f.at[1]) < (shoots ? 6 : 1.8) && clear(f, h);
    if (shoots && far < 4.5 && o.next > 0) { const away = Vec3.add(f.at, Vec3.scale(Vec3.normalize([f.at[0] - h.at[0], 0, f.at[2] - h.at[2]]), 5)), to = nav.nearest(away, { reach: 4 }); if (to) walk(ctx, o, to.point, f.nature.run); else look(f, h.at, 6, dt); continue; }
    const turn = o.next <= 0 && striking() < (journey().place === "vale" ? 1 : 2);
    if (sees && turn && Math.abs(turnTo(f.yaw, Math.atan2(h.at[0] - f.at[0], h.at[2] - f.at[2]))) < 0.5) {
      o.mind = "strike"; o.blow = f.kind === "brute" && ctx.random("foes") < 0.45 ? 1 : 0; nav.stop(ctx, f.root);
      act(f, shoots ? "Cast" : f.kind === "brute" ? (o.blow ? "Sweep" : "Slam") : "Swipe", f.kind === "brute" ? 0.95 : 1, 0.14);
      if (shoots) play(ctx, "cast", f.at);
      continue;
    }
    if (sees && turn) { nav.stop(ctx, f.root); look(f, h.at, 6, dt); }
    else if (sees) {
      // Waits for its turn: goes round, a little closer or further away.
      const side = Number(f.root & 1n) * 2 - 1, wanted = shoots ? 9 : reach + 0.7, way = Vec3.normalize([h.at[0] - f.at[0], 0, h.at[2] - f.at[2]]), step = Vec3.add(Vec3.scale([way[2] * side, 0, -way[0] * side], 1), Vec3.scale(way, Math.max(-1, Math.min(1, far - wanted))));
      const at = Vec3.addScaled(f.at, step, 0.6), ok = nav.nearest(at, { reach: 0.6, mesh: f.kind === "brute" ? "large" : "people" });
      nav.stop(ctx, f.root); look(f, h.at, 6, dt); if (ok) f.go = Vec3.scale(step, f.nature.walk * 0.7);
    } else walk(ctx, o, h.at, far > 4 ? f.nature.run : Math.min(f.nature.run, f.nature.walk * 1.6));
  }
}
/** Goes there by itself, around walls and the others. */
function walk(ctx: StepContext, o: Foe, to: Vec3, fast: number): void {
  const { f } = o, a = ctx.get(f.root, Agent)!;
  if (flat(to, f.at) < 0.8) { nav.stop(ctx, f.root); return; }
  if (o.told <= 0) { ctx.set(f.root, Agent, { speed: fast }); nav.go(ctx, f.root, to); o.told = 0.3; }
  o.told -= ctx.dt;
  f.go = [a.velocity[0], 0, a.velocity[2]];
  const v = Math.hypot(f.go[0], f.go[2]);
  if (v > 0.2) f.yaw += turnTo(f.yaw, Math.atan2(f.go[0], f.go[2])) * (1 - Math.exp(-9 * ctx.dt));
}
const clear = (f: Fighter, h: Fighter): boolean => { const from: Vec3 = [f.at[0], f.at[1] + 1.3, f.at[2]], to: Vec3 = [h.at[0], h.at[1] + 1.1, h.at[2]], way = Vec3.sub(to, from); return physics.raycast(from, way, Vec3.length(way), { layers: ["still", "prop"] }) === null; };

function strike(ctx: StepContext, o: Foe, h: Fighter): void {
  const { f } = o, t = along(f);
  if (over(f) || !f.act) { rest(f); o.mind = "chase"; o.next = f.kind === "slinger" ? 1.8 + ctx.random("foes") * 1.4 : 0.8 + ctx.random("foes") * 1.5; o.wait = 0.25; return; }
  if (f.act === "Cast") {
    look(f, h.at, t < 0.5 ? 6 : 1, ctx.dt);
    if (t > 0.3 && t < 0.52) burst(ctx, "frost", hand(f, 1.9), 1, 0.6);
    if (t > 0.54 && f.met.size === 0) { f.met.add(f); ice(ctx, hand(f, 1.6), [h.at[0] + h.go[0] * 0.25, h.at[1] + 0.95, h.at[2] + h.go[2] * 0.25]); play(ctx, "swing", f.at); }
    return;
  }
  const kinds = { Swipe: { from: 0.5, to: 0.64, power: 17, reach: 2.2, wide: 1.1, lunge: 3.4, push: 4 }, Slam: { from: 0.55, to: 0.66, power: 34, reach: 3.1, wide: 0.75, lunge: 2.6, push: 8 }, Sweep: { from: 0.5, to: 0.68, power: 26, reach: 3.0, wide: 1.9, lunge: 1.8, push: 8 } } as const, k = kinds[f.act as "Swipe"];
  look(f, h.at, t < k.from - 0.12 ? 4.5 : 0.5, ctx.dt);
  if (t > k.from - 0.1 && t < k.to) { f.go = Vec3.scale(ahead(f.yaw), k.lunge); if (!f.met.has(f)) { f.met.add(f); play(ctx, f.kind === "brute" ? "heavy" : "swing", f.at); } }
  if (t > k.from && t < k.to && before(f, h.at, k.reach + h.nature.radius, k.wide)) hurt(ctx, h, k.power, f.at, k.push, f);
  if (f.act === "Slam" && t > k.to && o.blow === 0) { o.blow = 2; const at = Vec3.addScaled(f.at, ahead(f.yaw), 2.1); burst(ctx, "dust", at, 22, 3.4, [0, 0.3, 0], 0.7); play(ctx, "slam", f.at, 0.8); game.shake = Math.max(game.shake, 0.5 / (1 + flat(f.at, h.at) / 6)); }
}
const hand = (f: Fighter, high: number): Vec3 => { const a = ahead(f.yaw); return [f.at[0] + a[0] * 0.6 - a[2] * 0.3, f.at[1] + high, f.at[2] + a[2] * 0.6 + a[0] * 0.3]; };
