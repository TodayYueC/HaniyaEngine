// Pip: runs, jumps, pushes, throws. The numbers below are the feel of the game.
import { defineSystem, Transform, type EntityId, type StepContext } from "@haniya/engine";
import { Camera2D, Cue, Light2D, Sprite, SpriteAnimation, sprites } from "@haniya/2d-kit";
import { Body, physics } from "@haniya/physics-box2d";
import { game } from "./state";
import { progress, save } from "./save";
import { play } from "./sounds";
import { all, burst, cell, near, put, remove, shake, solid, throwSpark, world, type Being, type Vec2 } from "./world";

const RUN = 7, START = 62, STOP = 80, TURN = 110, AIR = 0.7;            // Units a second, and a second for each.
const GRAVITY = 44, JUMP = 16.4, FALL = 19, CUT = 0.45;                 // 3 tiles high; let go early and it is lower.
const LATE = 0.09, EARLY = 0.12, DROP = 0.22, SAFE = 1.3, AGAIN = 0.32;  // Seconds.
const SIZE: Vec2 = [0.6, 0.94];

export interface Hero extends Being { full: number; ground: EntityId | null; left: number; asked: number; drop: number; hurt: number; cool: number; back: Vec2; firm: Vec2; image: string; held: boolean }
export let hero: Hero | null = null;

export function arrive(ctx: StepContext): void {
  const start = world!.level.things.find((t) => t.kind === "start")!;
  const b = put(ctx, "start", start, { clip: "pip/stand", z: 1.5, glow: 0.3, light: { color: [1, 0.82, 0.55], radius: 7, intensity: 1.15 } });
  hero = Object.assign(b, { full: 3, ground: null, left: 0, asked: 9, drop: 0, hurt: 0, cool: 0, back: [start.x, start.y] as Vec2, firm: [start.x, start.y] as Vec2, image: "pip/stand", held: false });
  hero.health = 3; hero.way = 1;
}
export const vanish = (): void => { hero = null; };

/** Takes a heart; `from` is where it came from. */
export function hurt(ctx: StepContext, from: number | null): void {
  const h = hero!;
  if (h.hurt > 0 || game.stage !== "playing") return;
  h.health--; h.hurt = SAFE;
  if (from !== null) { h.vx = h.x < from ? -8 : 8; h.vy = 9; }
  play(ctx, "hurt"); shake(0.25);
  if (h.health <= 0) { progress.journey!.falls++; burst(ctx, h.x, h.y, [1, 0.8, 0.4], 18, 8); game.go("lost"); }
}
/** Back at the last lantern, or for a stumble at the last firm ground. */
export function revive(at: Vec2, full: boolean): void {
  const h = hero!;
  [h.x, h.y] = at; h.vx = h.vy = 0; h.hurt = SAFE;
  if (full) h.health = h.full;
}

function move(ctx: StepContext, h: Hero, dt: number): void {
  const wish = Math.max(-1, Math.min(1, ctx.action("right") - ctx.action("left"))), grounded = h.ground !== null;
  const rate = (Math.abs(wish) < 0.2 ? STOP : wish * h.vx < 0 ? TURN : START) * (grounded ? 1 : AIR), goal = Math.abs(wish) < 0.2 ? 0 : wish * RUN;
  h.vx += Math.max(-rate * dt, Math.min(rate * dt, goal - h.vx));
  if (Math.abs(wish) > 0.2) h.way = wish > 0 ? 1 : -1;
  h.left = grounded ? 0 : h.left + dt; h.asked += dt; h.drop -= dt; h.hurt -= dt; h.cool -= dt;
  if (ctx.actionPressed("jump")) h.asked = 0;
  if (h.asked < EARLY && h.left < LATE) {
    h.asked = 9; h.left = 9;
    if (ctx.action("down") > 0.4 && h.ground !== null && world!.planks.includes(h.ground)) h.drop = DROP;
    else { h.vy = JUMP; h.held = true; play(ctx, "jump"); }
    h.ground = null;
  }
  if (h.held && ctx.action("jump") === 0) { h.held = false; if (h.vy > 0) h.vy *= CUT; }
  if (ctx.actionPressed("throw") && h.cool <= 0) {
    h.cool = AGAIN;
    const up = ctx.action("up") > 0.4, x = h.x + h.way * 0.35;
    throwSpark(ctx, solid(x, h.y) ? h.x : x, h.y + 0.1, up ? h.way * 2.5 : h.way * 12 + h.vx * 0.3, up ? 14 : 3.5);
  }
  h.vy = Math.max(-FALL, h.vy - GRAVITY * dt);

  const lift = grounded ? all("platform").find((p) => p.e === h.ground) : undefined, was = h.vy, clings = grounded && h.vy <= 0;  // Feet stay on the ground down a slope.
  const way: Vec2 = [(h.vx + (lift?.vx ?? 0)) * dt, (clings ? h.vy + (lift?.vy ?? 0) - Math.abs(h.vx) - 1 : h.vy) * dt];
  const slid = physics.slide(SIZE, [h.x, h.y], way, { except: h.drop > 0 ? world!.planks : [], slope: 0.9 });
  const x = slid.position[0], y = clings && slid.ground === null ? Math.max(slid.position[1], h.y + h.vy * dt) : slid.position[1];
  // What is loose gives way when it is leaned on.
  for (const crate of all("crate")) if (!crate.on && slid.touches.includes(crate.e) && slid.ground !== null && wish * (crate.x - x) > 0.2 && Math.abs(crate.y - y) < 0.7) {
    ctx.set(crate.e, Body, { velocity: [wish * 2.6, ctx.get(crate.e, Body)!.velocity[1]] });
    h.vx = wish * 2.6;
  }
  if (Math.abs(x - h.x) < Math.abs(way[0]) * 0.2 && !slid.touches.some((e) => all("crate").some((c) => c.e === e))) h.vx *= 0.5;
  if (h.vy > 0 && y - h.y < way[1] * 0.3) h.vy = 0;  // The ceiling.
  h.x = x; h.y = y;
  if (slid.ground !== null && h.vy <= 0) {
    if (h.ground === null && was < -9) play(ctx, "land", Math.min(1, -was / 18));
    h.vy = 0; h.ground = slid.ground;
  } else h.ground = null;
}

const danger = (x: number, y: number) => cell(x, y)?.kind === "hurts";
defineSystem({
  name: "glimmer.hero", phase: "PreGame", after: ["glimmer.game"], reads: [Transform, Cue], writes: [Body, Sprite, SpriteAnimation, Camera2D, Light2D],
  run(ctx: StepContext) {
    if (!world || !hero) return;
    const h = hero, dt = ctx.dt;
    h.since += dt;
    if (game.running && world.ready) {
      move(ctx, h, dt);
      const feet = h.y - 0.42;
      if (h.ground !== null && world.ground.includes(h.ground) && !danger(h.x - 0.8, feet) && !danger(h.x + 0.8, feet) && solid(h.x - 0.7, feet - 0.4) && solid(h.x + 0.7, feet - 0.4)) h.firm = [h.x, h.y];
      if (h.y < -1 || danger(h.x - 0.18, feet - 0.02 + 0.25) || danger(h.x + 0.18, feet + 0.23)) {
        burst(ctx, h.x, h.y, [0.6, 0.85, 1], 12);
        h.hurt = 0;
        hurt(ctx, null);
        if (h.health > 0) revive(h.firm, false);
      }
      for (const l of all("lantern")) if (near(h, l, 0.8, 1.1)) light(ctx, l);
      for (const c of all("crystal")) if (near(h, c, 0.7, 0.8)) {
        progress.journey!.crystals.push(c.state);
        play(ctx, "crystal"); burst(ctx, c.x, c.y, [0.5, 0.95, 1], 8, 4);
        remove(ctx, c);
      }
      for (const cue of ctx.events(Cue)) if (cue.entity === h.e && cue.cue === "step") play(ctx, "step");
    }
    ctx.setTransform(h.e, { position: [h.x, h.y + 0.03, 1.5] });
    const image = h.hurt > SAFE - 0.35 ? "pip/hurt" : h.ground === null ? (h.vy > 0 ? "pip/jump" : "pip/fall") : Math.abs(h.vx) > 0.6 ? "pip/run" : "pip/stand";
    if (h.since > 0.05) {
      if (image !== h.image) sprites.play(ctx, h.e, (h.image = image));
      const seen = game.stage === "lost" ? 0 : h.hurt > 0 && Math.floor(h.hurt * 14) % 2 ? 0.35 : 1;
      ctx.set(h.e, Sprite, { flipX: h.way < 0, color: [1, 1, 1, seen] });
      ctx.set(h.e, Light2D, { intensity: (game.stage === "lost" ? 0.2 : 1.15) * (1 + 0.04 * Math.sin(world.seconds * 9)) });
    }
  },
});

export function shine(ctx: StepContext, l: Being, image: string): void {
  l.on = true; l.since = 0;
  ctx.set(l.e, Sprite, { image, glow: 1.1 });
  ctx.set(l.e, Light2D, { on: true });
}
export function light(ctx: StepContext, l: Being): void {
  if (l.on) return;
  shine(ctx, l, "lantern-on");
  hero!.back = [l.x, l.y];
  save();
  play(ctx, "lantern"); burst(ctx, l.x, l.y + 0.5, [1, 0.8, 0.4], 14);
}
export function douse(ctx: StepContext, l: Being): void {
  if (!l.on) return;
  l.on = false;
  ctx.set(l.e, Sprite, { image: "lantern-off", glow: 0 });
  ctx.set(l.e, Light2D, { on: false });
  burst(ctx, l.x, l.y + 0.5, [0.4, 0.25, 0.6], 8, 3);
}
