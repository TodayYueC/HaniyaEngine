// The wayfarer: what the keys do.
import { Scalar, Vec3, type StepContext } from "@haniya/engine";
import { physics } from "@haniya/physics-jolt";
import { act, alive, along, before, hurt, look, natures, over, rest, type Fighter } from "./fighters";
import { burst } from "./effects";
import { play } from "./sounds";
import { ahead, flat, game, journey, turnTo } from "./state";
import { world, type Deed, type Foe } from "./world";
import type { MoveName } from "./moves";

export const hero = { /** Breath for cuts and rolls, up to 100. */ breath: 100, held: 0, /** What was pressed a moment ago and is done as soon as it can be. */ next: "" as "" | "light" | "heavy" | "roll" | "heal", nextFor: 0, combo: 0, foe: null as Foe | null, deed: null as Deed | null, /** Where the camera looks from. */ yaw: 0, swift: 0, low: 0 };
interface Cut { hits: readonly [number, number]; power: number; reach: number; wide: number; breath: number; /** From here on the next one may follow. */ on: number; step: number; push: number; speed: number }
const cuts: Partial<Record<MoveName, Cut>> = {
  Cut1: { hits: [0.36, 0.58], power: 14, reach: 2.3, wide: 1.5, breath: 13, on: 0.62, step: 3.4, push: 2.5, speed: 1.12 }, Cut2: { hits: [0.32, 0.56], power: 15, reach: 2.3, wide: 1.5, breath: 13, on: 0.62, step: 3.2, push: 2.5, speed: 1.12 },
  Cut3: { hits: [0.42, 0.6], power: 26, reach: 2.6, wide: 0.9, breath: 18, on: 0.74, step: 4.6, push: 5.5, speed: 1.1 }, Heavy: { hits: [0.44, 0.62], power: 42, reach: 2.9, wide: 1.5, breath: 32, on: 0.78, step: 4.4, push: 7.5, speed: 1.05 },
};
export const might = (): number => 1 + 0.18 * journey().might;
export const flaskPower = 48;
export const vigorOf = (): number => natures.wayfarer.health + 20 * journey().vigor;

export function heroStep(ctx: StepContext, dt: number): void {
  const w = world!, h = w.hero, free = game.stage === "playing";
  h.go = [0, 0, 0]; hero.nextFor -= dt; hero.held -= dt; if (hero.nextFor <= 0) hero.next = "";
  hero.low = alive(h) && h.health < h.most * 0.3 ? hero.low + dt : 0;
  if (hero.held <= 0) hero.breath = Math.min(100, hero.breath + 46 * dt);
  if (!free) { h.safe = true; hero.foe = null; hero.deed = null; if (h.act && over(h) && h.act !== "Kneel" && h.act !== "Die") rest(h); return; }
  h.safe = false;
  if (!alive(h)) return;
  for (const name of ["light", "heavy", "roll", "heal"] as const) if (ctx.actionPressed(name)) { hero.next = name; hero.nextFor = 0.28; }
  aim(ctx, h);
  const x = ctx.action("right") - ctx.action("left"), z = ctx.action("ahead") - ctx.action("back"), much = Math.min(1, Math.hypot(x, z)), to = Math.atan2(-Math.sin(hero.yaw) * z + Math.cos(hero.yaw) * x, -Math.cos(hero.yaw) * z - Math.sin(hero.yaw) * x);
  const cut = h.act ? cuts[h.act] : undefined, t = along(h);
  const ready = !h.act || (h.act === "Roll" && t > 0.8) || (cut !== undefined && t >= cut.on);

  if (hero.next && ready && (h.grounded || h.fall > -3)) {
    const want = hero.next; hero.next = "";
    if (want === "roll" && hero.breath > 0) { if (much > 0.2) h.yaw = to; act(h, "Roll", 1.02, 0.05); spend(24); play(ctx, "roll"); burst(ctx, "dust", h.at, 5, 1.2); hero.combo = 0; }
    else if (want === "heal" && h.health < h.most) { if (journey().flasks > 0) { act(h, "Drink", 1.15); play(ctx, "drink"); } else game.say("flask", 2); }
    else if ((want === "light" || want === "heavy") && hero.breath > 0) {
      const chain = cut !== undefined && want === "light" && h.act !== "Heavy" && h.act !== "Cut3" ? hero.combo % 3 : 0, move: MoveName = want === "heavy" ? "Heavy" : (["Cut1", "Cut2", "Cut3"] as const)[chain]!;
      hero.combo = chain + 1;
      if (hero.foe) h.yaw = Math.atan2(hero.foe.f.at[0] - h.at[0], hero.foe.f.at[2] - h.at[2]); else { if (much > 0.2) h.yaw = to; help(h); }
      act(h, move, cuts[move]!.speed, 0.07); spend(cuts[move]!.breath);
    }
  } else if (h.act && over(h)) { rest(h); hero.combo = 0; }

  if (h.act === "Roll") { h.safe = along(h) > 0.06 && along(h) < 0.66; h.go = Vec3.scale(ahead(h.yaw), 8.6 * (1 - Scalar.smoothstep(0.45, 1, along(h)))); }
  else if (h.act === "Drink") { if (along(h) > 0.55 && h.met.size === 0) { h.met.add(h); journey().flasks--; h.health = Math.min(h.most, h.health + flaskPower); burst(ctx, "heal", [h.at[0], h.at[1] + 1, h.at[2]], 40, 1.6, [0, 0.3, 0], 0.5); } move(h, to, much, 1.5, dt); }
  else if (h.act) { const c = cuts[h.act]; if (c) blow(ctx, h, c); }
  else move(h, to, much, natures.wayfarer.run, dt);
  hero.swift = Math.hypot(h.go[0], h.go[2]);
  if (h.grounded && !h.act && hero.swift > 0.5) { h.steps += hero.swift * dt; if (h.steps > (hero.swift > 3 ? 1.75 : 0.95)) { h.steps = 0; const snow = w.place.name === "summit"; play(ctx, snow ? "snow" : "step", undefined, 0.55); burst(ctx, snow ? "snow" : "dust", h.at, 2, 0.6); } }

  hero.deed = h.act ? null : w.deeds.filter((d) => d.open() && flat(d.at, h.at) < d.reach && Math.abs(d.at[1] - h.at[1]) < 2.5).sort((a, b) => flat(a.at, h.at) - flat(b.at, h.at))[0] ?? null;
  if (hero.deed && ctx.actionPressed("use")) { hero.deed.run(ctx); hero.deed = null; }
}
const spend = (n: number) => { hero.breath = Math.max(-20, hero.breath - n); hero.held = 0.55; };
function move(h: Fighter, to: number, much: number, fast: number, dt: number): void {
  if (much < 0.1) return;
  h.yaw += turnTo(h.yaw, to) * (1 - Math.exp(-14 * dt));
  h.go = Vec3.scale(ahead(h.yaw), fast * much * (0.35 + 0.65 * Math.max(0, Math.cos(turnTo(h.yaw, to)))));
}
/** Without a chosen foe a cut goes to the one that was probably meant. */
function help(h: Fighter): void {
  const near = world!.foes.filter((o) => alive(o.f) && before(h, o.f.at, 3.6 + o.f.nature.radius, 1)).sort((a, b) => flat(a.f.at, h.at) - flat(b.f.at, h.at))[0];
  if (near) h.yaw = Math.atan2(near.f.at[0] - h.at[0], near.f.at[2] - h.at[2]);
}
function blow(ctx: StepContext, h: Fighter, c: Cut): void {
  const t = along(h), from = c.hits[0] - 0.16;
  if (hero.foe && t < c.hits[0]) look(h, hero.foe.f.at, 7, ctx.dt);
  const close = hero.foe !== null && flat(hero.foe.f.at, h.at) < hero.foe.f.nature.radius + 1.1;
  if (t > from && t < c.hits[1] && !close) h.go = Vec3.scale(ahead(h.yaw), c.step);
  if (t > c.hits[0] - 0.06 && !h.met.has(h)) { h.met.add(h); play(ctx, h.act === "Heavy" ? "heavy" : "swing"); }
  if (t < c.hits[0] || t > c.hits[1]) return;
  for (const { f } of world!.foes) if (before(h, f.at, c.reach + f.nature.radius, c.wide, 2.6)) { if (hurt(ctx, f, c.power * might(), h.at, c.push, h)) ctx.rumble(0, { low: 0.2, high: 0.5, seconds: 0.1 }); }
  for (const m of world!.marks) if (before(h, m.at, c.reach + m.reach, c.wide, 3) && m.hit(ctx)) { game.still = 0.06; game.shake = 0.3; }
  // Crates and rubble fly.
  if (t - (ctx.dt * h.speed) / 0.7 < c.hits[0]) for (const hit of physics.overlap({ sphere: 1.3 }, Vec3.addScaled([h.at[0], h.at[1] + 0.8, h.at[2]], ahead(h.yaw), 1.2), { layers: ["default"] })) physics.impulse(hit.entity, Vec3.add(Vec3.scale(ahead(h.yaw), c.power * 26), [0, c.power * 9, 0]));
}
/** Q keeps the eye on a foe; to the side of the mouse or the stick is the next one. */
function aim(ctx: StepContext, h: Fighter): void {
  const sees = (o: Foe) => alive(o.f) && flat(o.f.at, h.at) < 24 && Math.abs(o.f.at[1] - h.at[1]) < 6, off = (o: Foe) => Math.abs(turnTo(hero.yaw + Math.PI, Math.atan2(o.f.at[0] - h.at[0], o.f.at[2] - h.at[2])));
  const pick = (max: number) => world!.foes.filter((o) => sees(o) && off(o) < max).sort((a, b) => flat(a.f.at, h.at) * (1 + off(a)) - flat(b.f.at, h.at) * (1 + off(b)))[0] ?? null;
  if (hero.foe && !sees(hero.foe)) hero.foe = alive(hero.foe.f) ? null : pick(1.6);
  if (ctx.actionPressed("aim")) hero.foe = hero.foe ? null : pick(1.4);
}
