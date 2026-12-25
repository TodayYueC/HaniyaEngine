// What lives in the dark. A spark ends all of them, a jump on the head those that are soft.
import { defineSystem, type StepContext } from "@haniya/engine";
import { Light2D, Sprite, SpriteAnimation, sprites } from "@haniya/2d-kit";
import { game } from "./state";
import { douse, hero, hurt, shine } from "./hero";
import { play } from "./sounds";
import { all, burst, door, near, remove, shake, solid, world, type Being } from "./world";

const VIOLET: [number, number, number] = [0.55, 0.3, 0.85];

function wound(ctx: StepContext, b: Being): void {
  burst(ctx, b.x, b.y, VIOLET, 12);
  if (--b.health > 0) { b.vx = 0; b.since = -0.5; play(ctx, "land"); return; }
  play(ctx, "gone"); shake(0.1);
  remove(ctx, b);
}
/** Whether the hero comes down on it. */
const stomped = (b: Being, half: number) => hero!.vy < -1 && near(hero!, b, 0.85, 1.1) && hero!.y > b.y + half * 0.6;

function walk(ctx: StepContext, b: Being, speed: number, half: number): void {
  const ahead = b.x + b.way * 0.55;
  if (solid(ahead, b.y) || !solid(ahead, b.y - half - 0.5) || all("crate").some((c) => near({ x: ahead, y: b.y }, c, 0.5, 0.7))) b.way = b.way > 0 ? -1 : 1;
  else b.x += b.way * speed * ctx.dt;
}
function fly(ctx: StepContext, b: Being): void {
  const h = hero!, dx = h.x - b.x, dy = h.y - b.y, away = Math.hypot(dx, dy);
  if (b.state !== "dive" && b.since > 1.6 && away < 7 && game.stage === "playing") { b.state = "dive"; b.since = 0; b.vx = (dx / away) * 7; b.vy = (dy / away) * 7; }
  if (b.state === "dive") {
    if (b.since > 0.9 || solid(b.x + b.vx * 0.06, b.y + b.vy * 0.06)) { b.state = "home"; b.since = 0; }
  } else {
    const tx = b.home.x + Math.sin(world!.seconds * 1.1 + b.home.x) * 1.6 - b.x, ty = b.home.y + Math.sin(world!.seconds * 2.7) * 0.4 - b.y;
    b.vx += (tx * 1.6 - b.vx) * Math.min(1, ctx.dt * 4); b.vy += (ty * 1.6 - b.vy) * Math.min(1, ctx.dt * 4);
  }
  b.x += b.vx * ctx.dt; b.y += b.vy * ctx.dt;
  b.way = b.vx < 0 ? -1 : 1;
}

// The Hush floats over its cave and puts out the lanterns. When all three burn at once it falls down, and can be hurt.
function hush(ctx: StepContext, b: Being): void {
  const h = hero!, lamps = all("lantern").filter((l) => l.x > b.home.x - 12), rage = 4 - b.health, dt = ctx.dt;
  const turn = (state: string) => { b.state = state; b.since = 0; };
  switch (b.state) {
    case "": turn("asleep"); break;
    case "asleep":
      if (h.x > b.home.x - 9) { turn("wake"); play(ctx, "roar"); shake(0.4); game.say("hush"); door(ctx, { kind: "door", x: b.home.x - 10, y: 3.5, high: 5 }).state = "wall"; h.back = [h.x, h.y]; }
      break;
    case "wake": if (b.since > 1.2) turn("float"); break;
    case "float": {
      const tx = b.home.x + Math.sin(world!.seconds * (0.5 + rage * 0.12)) * 8.5, ty = 10.4 + Math.sin(world!.seconds * 1.7) * 0.7;
      b.x += (tx - b.x) * Math.min(1, dt * 1.8); b.y += (ty - b.y) * Math.min(1, dt * 2.4);
      if (lamps.every((l) => l.on)) { turn("fall"); play(ctx, "roar"); shake(0.5); game.say("now"); sprites.play(ctx, b.e, "hush/stunned"); }
      else if (b.since > 4.6 - rage * 0.7) { turn("dive"); const lamp = lamps.find((l) => l.on && l.since > 1.5), to = lamp && b.health < 3 ? lamp : h, away = Math.hypot(to.x - b.x, to.y - b.y) || 1; b.vx = ((to.x - b.x) / away) * (8 + rage); b.vy = ((to.y - b.y) / away) * (8 + rage); play(ctx, "throw", 0.7); }
      break;
    }
    case "dive":
      if (b.since > 0.45) { b.x += b.vx * dt; b.y += b.vy * dt; } else b.x += Math.sin(b.since * 70) * 0.05;  // It trembles before it comes.
      for (const l of lamps) if (near(b, l, 1.3, 1.6)) douse(ctx, l);
      if (b.y < 4.2 || b.since > 1.7) turn("float");
      break;
    case "fall":
      b.y = Math.max(4, b.y - 16 * dt);
      if (b.since > 5.5) rise();
      break;
    case "dying":
      if (Math.floor(b.since * 12) !== Math.floor((b.since - dt) * 12)) burst(ctx, b.x + (ctx.random("boss") - 0.5) * 2.4, b.y + (ctx.random("boss") - 0.5) * 2, [1, 0.5, 0.7], 10, 7);
      if (b.since > 2) { remove(ctx, b); for (const g of all("great")) shine(ctx, g, "great-on"); play(ctx, "gate"); game.go("won"); }
      break;
  }
  function rise(): void { turn("float"); sprites.play(ctx, b.e, "hush/look"); for (const l of lamps) douse(ctx, l); }
  if (b.state === "fall" && b.since > 0.5) {
    const spark = all("spark").find((s) => near(s, b, 1.4, 1.2)), stomp = stomped(b, 0.9);
    if (spark || stomp) {
      if (spark) remove(ctx, spark);
      if (stomp) h.vy = 15;
      b.health--; play(ctx, "gone"); shake(0.5); burst(ctx, b.x, b.y, [1, 0.45, 0.65], 26, 9);
      if (b.health <= 0) turn("dying"); else { rise(); play(ctx, "roar"); }
    }
  } else if ((b.state === "float" || b.state === "dive") && near(h, b, 1.25, 1.2)) hurt(ctx, b.x);
}

defineSystem({
  name: "glimmer.foes", phase: "PreGame", after: ["glimmer.things"], writes: [Sprite, SpriteAnimation, Light2D],
  run(ctx: StepContext) {
    if (!world?.ready || !hero || !game.running) return;
    for (const b of [...world.beings]) {
      const soft = b.kind === "shade" || b.kind === "bat";
      if (b.gone || (!soft && b.kind !== "crawler" && b.kind !== "boss") || world.seconds < 0.05) continue;
      if (b.kind === "boss") hush(ctx, b);
      else {
        const half = b.kind === "shade" ? 0.4 : 0.31;
        if (b.kind === "bat") fly(ctx, b);
        else if (b.since > 0) walk(ctx, b, b.kind === "shade" ? 1.5 : 1.1, half);
        const spark = all("spark").find((s) => near(s, b, 0.6));
        if (spark) { remove(ctx, spark); wound(ctx, b); }
        else if (soft && stomped(b, half)) { hero.vy = ctx.action("jump") ? 16 : 10; wound(ctx, b); }
        else if (near(hero, b, 0.62, 0.72)) hurt(ctx, b.x);
      }
      if (b.gone) continue;
      ctx.setTransform(b.e, { position: [b.x, b.y, b.kind === "boss" ? 2 : 1.2] });
      ctx.set(b.e, Sprite, { flipX: b.kind === "crawler" ? b.way < 0 : b.kind === "boss" ? hero.x < b.x : b.way > 0 });
    }
  },
});
