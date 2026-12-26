import { Vec3 } from "@haniya/engine";
import { burst } from "./effects";
import { act, along, before, hurt, look, over, rest } from "./fighters";
import { ring, spear } from "./shots";
import { play, sing } from "./sounds";
import { ARENA } from "./summit";
import { ahead, flat, game } from "./state";
import { world } from "./world";
const blows = {
  Slam: { from: 0.54, to: 0.66, power: 38, reach: 5.2, wide: 0.62, lunge: 3.2, push: 10 },
  Sweep: { from: 0.5, to: 0.64, power: 30, reach: 5, wide: 1.7, lunge: 2.4, push: 9 }
};
function wardenStep(ctx, o, dt) {
  const { f } = o, h = world.hero, free = game.stage === "playing" && h.health > 0, far = flat(h.at, f.at), t = along(f), angry = o.phase;
  o.wait -= dt;
  f.cold = 0.25 + (angry - 1) * 0.35;
  if (o.mind === "sleep") {
    if (f.act !== "Sleep") act(f, "Sleep");
    f.safe = true;
    if (free && far < o.spot.wake) {
      o.awake = true;
      o.mind = "rise";
      act(f, "Roar", 0.75, 0.9);
      game.say("warden", 5);
      sing(ctx, "warden");
      play(ctx, "roar");
    }
    return;
  }
  if (o.mind === "rise") {
    if (t > 0.2) game.shake = Math.max(game.shake, 0.4 * (1 - t));
    burst(ctx, "snow", [f.at[0], f.at[1] + 0.4, f.at[2]], 2, 3, [0, 0.5, 0], 2.4);
    if (over(f)) {
      f.safe = false;
      o.mind = "chase";
      o.wait = 0.4;
      rest(f);
    }
    return;
  }
  if (o.phase < 3 && f.health < f.most * (1 - o.phase / 3) && o.mind === "chase") {
    o.phase++;
    o.mind = "call";
    o.told = 0;
    f.safe = true;
    act(f, "Roar", 0.8, 0.2);
    play(ctx, "roar");
    game.shake = 0.8;
    ring(ctx, [f.at[0], f.at[1] + 0.2, f.at[2]], 16, 16);
    return;
  }
  if (o.mind === "call") {
    burst(ctx, "frost", [f.at[0], f.at[1] + 2.6, f.at[2]], 2, 5, [0, 0.2, 0], 1.4);
    o.told -= dt;
    if (o.told <= 0 && t < 0.85) {
      o.told = 0.17;
      const a = ctx.random("foes") * 6.283, r = Math.sqrt(ctx.random("foes")) * 6;
      spear(ctx, inside(h.at[0] + Math.cos(a) * r, h.at[2] + Math.sin(a) * r), 0.9);
    }
    if (over(f)) {
      f.safe = false;
      o.mind = "chase";
      o.wait = 0.5;
      rest(f);
    }
    return;
  }
  if (o.mind === "strike") {
    if (over(f)) {
      if (o.blow > 0 && free && far < 7) {
        o.blow--;
        o.told = 0;
        act(f, f.act === "Slam" ? "Sweep" : "Slam", 0.92 + 0.1 * angry, 0.16);
        return;
      }
      o.mind = "chase";
      o.wait = 1.75 - 0.3 * angry + ctx.random("foes") * 0.5;
      rest(f);
      return;
    }
    if (f.act === "Cast") {
      look(f, h.at, 2.5, dt);
      o.told -= dt;
      if (t > 0.3 && o.told <= 0 && o.blow > 0) {
        o.blow--;
        o.told = 0.2;
        const lead = 0.45 * ctx.random("foes");
        spear(ctx, inside(h.at[0] + h.go[0] * lead, h.at[2] + h.go[2] * lead), 0.75);
      }
      return;
    }
    const k = blows[f.act];
    look(f, h.at, t < k.from - 0.14 ? 2.6 + 0.5 * angry : 0.25, dt);
    if (t > k.from - 0.16 && t < k.to) {
      if (far > 2.6) f.go = Vec3.scale(ahead(f.yaw), k.lunge * (far > 5 ? 2 : 1));
      if (!f.met.has(f)) {
        f.met.add(f);
        play(ctx, "heavy", void 0, 1.2);
      }
    }
    if (t > k.from && t < k.to && before(f, h.at, k.reach, k.wide, 3)) hurt(ctx, h, k.power, f.at, k.push, f);
    if (f.act === "Slam" && t > 0.6 && o.told >= 0) {
      o.told = -1;
      const at = Vec3.addScaled(f.at, ahead(f.yaw), 3.9);
      at[1] += 0.15;
      burst(ctx, "snow", at, 40, 6, [0, 0.5, 0], 1);
      burst(ctx, "frost", at, 40, 7, [0, 0.6, 0], 0.6);
      play(ctx, "slam");
      game.shake = 0.9;
      ctx.rumble(0, { low: 1, high: 0.4, seconds: 0.3 });
      if (angry > 1) ring(ctx, at, 7 + 3 * angry, 18);
    }
    return;
  }
  if (!free) {
    look(f, h.at, 1, dt);
    return;
  }
  look(f, h.at, 2.4, dt);
  if (o.wait > 0) {
    if (far > 6) f.go = Vec3.scale(ahead(f.yaw), f.nature.walk);
    return;
  }
  if (far < 5.4 || far < 8 && ctx.random("foes") < 0.02) {
    o.mind = "strike";
    o.told = 0;
    o.blow = ctx.random("foes") < 0.25 + 0.2 * angry ? angry === 3 ? 2 : 1 : 0;
    act(f, !before(f, h.at, 9, 0.9, 3) || ctx.random("foes") < 0.45 ? "Sweep" : "Slam", 0.86 + 0.08 * angry, 0.2);
  } else if (ctx.random("foes") < 8e-3 * angry) {
    o.mind = "strike";
    o.told = 0;
    o.blow = 2 + angry * 2;
    act(f, "Cast", 0.7, 0.2);
    play(ctx, "cast");
  } else f.go = Vec3.scale(ahead(f.yaw), f.nature.walk + (far > 10 ? f.nature.run - f.nature.walk : 0));
}
const inside = (x, z) => {
  const dx = x - ARENA.x, dz = z - ARENA.z, r = Math.hypot(dx, dz), k = r > ARENA.r - 1.5 ? (ARENA.r - 1.5) / r : 1;
  return [ARENA.x + dx * k, ARENA.y + 0.12, ARENA.z + dz * k];
};
export {
  wardenStep
};
