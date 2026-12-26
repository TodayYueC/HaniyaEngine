import { MeshInstance, Quat, Transform, Vec3 } from "@haniya/engine";
import { Character } from "./packages/@haniya/physics-jolt/index.js";
import { Agent } from "./packages/@haniya/navigation-recast/index.js";
import { anim } from "./packages/@haniya/animation-gltf/index.js";
import { burst } from "./effects";
import { figures } from "./figures";
import { secondsOf } from "./moves";
import { play } from "./sounds";
import { ahead, flat, game, turnTo } from "./state";
const natures = {
  wayfarer: { health: 100, radius: 0.32, tall: 1.7, light: 1, calm: 0, walk: 2, run: 5.4, stride: 1, embers: 0 },
  husk: { health: 46, radius: 0.34, tall: 1.75, light: 1, calm: 0, walk: 1.5, run: 3.4, stride: 1, embers: 20 },
  slinger: { health: 34, radius: 0.32, tall: 1.8, light: 1.1, calm: 0, walk: 1.5, run: 3, stride: 1, embers: 26 },
  brute: { health: 150, radius: 0.62, tall: 2.4, light: 0.25, calm: 30, walk: 1.5, run: 2.7, stride: 1.4, embers: 70 },
  warden: { health: 440, radius: 1, tall: 4.4, light: 0, calm: 1e9, walk: 2.2, run: 4.2, stride: 2.2, embers: 500 }
};
const everybody = [];
const alive = (f) => f.health > 0;
function appear(ctx, kind, at, yaw, parent) {
  const nature = natures[kind], root = ctx.spawn({ member: kind });
  ctx.setTransform(root, { position: at, rotation: Quat.fromEuler(0, yaw, 0) });
  if (parent !== void 0) ctx.setParent(root, parent);
  ctx.add(root, Character, { layer: "people", height: nature.tall, radius: nature.radius, push: kind === "warden" ? 4e3 : 300, step: 0.45, slope: 0.95 });
  ctx.add(root, Agent, { mesh: kind === "brute" ? "large" : "people", moves: false, turns: 0, speed: nature.run, radius: nature.radius + 0.1, near: 0.4 });
  const model = ctx.spawnModel(figures[kind], { parent: root });
  anim.add(ctx, model.root, figures[kind], { play: "Stand" });
  const f = { kind, nature, root, body: model.root, parts: model.nodes, born: ctx.tick, at, yaw, go: [0, 0, 0], push: [0, 0, 0], fall: 0, grounded: true, health: nature.health, most: nature.health, act: "", time: 0, speed: 1, met: /* @__PURE__ */ new Set(), white: 0, gone: 0, cold: 0, safe: false, steps: 0, mercy: 0, stride: "Stand" };
  everybody.push(f);
  return f;
}
function vanish(ctx, f) {
  ctx.destroy(f.root);
  everybody.splice(everybody.indexOf(f), 1);
}
const there = (ctx, f) => ctx.tick > f.born && anim.ready(f.body);
function act(f, move, speed = 1, fade = 0.09) {
  f.act = move;
  f.time = 0;
  f.speed = speed;
  f.met.clear();
  anim.play(f.body, move, { fade, speed, loop: move === "Kneel" || move === "Sleep", restart: true });
}
function rest(f) {
  f.act = "";
  f.time = 0;
  f.stride = "Fall";
}
const along = (f) => f.act ? f.time * f.speed / secondsOf(f.act) : 0;
const over = (f) => along(f) >= 1;
const look = (f, at, rate, dt) => {
  const by = turnTo(f.yaw, Math.atan2(at[0] - f.at[0], at[2] - f.at[2]));
  f.yaw += Math.max(-rate * dt, Math.min(rate * dt, by));
};
function before(f, at, reach, wide, high = 2) {
  return flat(f.at, at) < reach && Math.abs(at[1] - f.at[1]) < high && (flat(f.at, at) < 0.5 || Math.abs(turnTo(f.yaw, Math.atan2(at[0] - f.at[0], at[2] - f.at[2]))) < wide);
}
function hurt(ctx, who, much, from, push, by) {
  if (!alive(who) || who.safe || who.mercy > 0 || by?.met.has(who)) return false;
  by?.met.add(who);
  who.health = Math.max(0, who.health - much);
  who.white = 1;
  const way = flat(from, who.at) > 0.01 ? Vec3.normalize([who.at[0] - from[0], 0, who.at[2] - from[2]]) : ahead(who.yaw + Math.PI), at = [who.at[0] - way[0] * who.nature.radius, who.at[1] + who.nature.tall * 0.6, who.at[2] - way[2] * who.nature.radius], hero = who.kind === "wayfarer";
  who.push = Vec3.scale(way, push * who.nature.light);
  burst(ctx, hero ? "spark" : "frost", at, hero ? 16 : 22, 4.5, [way[0] * 0.6, 0.5, way[2] * 0.6]);
  play(ctx, hero ? "hurt" : who.kind === "warden" || who.kind === "brute" ? "clang" : "cut", who.at);
  game.still = Math.max(game.still, hero ? 0.07 : much > 30 ? 0.1 : 0.05);
  game.shake = Math.max(game.shake, hero ? 0.55 : much > 30 ? 0.45 : 0.22);
  if (hero) ctx.rumble(0, { low: 0.7, high: 0.3, seconds: 0.18 });
  if (who.health <= 0) {
    act(who, "Die", hero ? 0.8 : 1);
    who.go = [0, 0, 0];
    ctx.set(who.root, Character, { layer: "gone" });
  } else if (hero) who.mercy = 0.75;
  if (who.health > 0 && much > who.nature.calm) act(who, "Hurt", hero ? 1.25 : 1);
  return true;
}
function stride(f) {
  if (f.act) return;
  const fast = Math.hypot(f.go[0], f.go[2]), n = f.nature, was = f.stride;
  f.stride = !f.grounded && f.fall < -4 ? "Fall" : fast < 0.15 ? "Stand" : f.kind === "wayfarer" ? fast < 3 ? "Walk" : "Run" : fast < n.walk * 1.25 || f.kind === "warden" || f.kind === "brute" ? "Shamble" : "Run";
  const step = f.stride === "Run" ? 3.7 : f.stride === "Walk" ? 1.7 : 1.35;
  if (was !== f.stride || fast > 0.15) anim.play(f.body, f.stride, { fade: 0.16, speed: f.stride === "Stand" || f.stride === "Fall" ? 1 : fast / (step * n.stride) * (f.stride === "Run" ? 0.64 : f.stride === "Walk" ? 1 : 1.5) });
}
function send(ctx, dt) {
  for (const f of everybody) {
    if (!there(ctx, f)) continue;
    f.time += dt;
    f.mercy -= dt;
    stride(f);
    f.push = Vec3.scale(f.push, Math.exp(-7 * dt));
    const now = ctx.get(f.root, Character), held = dt === 0;
    ctx.set(f.root, Character, { velocity: held ? [0, 0, 0] : [f.go[0] + f.push[0], now.velocity[1], f.go[2] + f.push[2]], gravity: held ? 0 : 1.6 });
    ctx.set(f.root, Transform, { rotation: Quat.fromEuler(0, f.yaw, 0) });
    f.white = Math.max(0, f.white - dt * 7);
    if (!alive(f) && f.kind !== "wayfarer" && f.time > (f.kind === "warden" ? 3 : 1.3)) f.gone = Math.min(1, f.gone + dt * (f.kind === "warden" ? 0.35 : 0.9));
    const params = [f.white * 0.55, f.gone, f.cold, 0];
    for (const part of f.parts) if (ctx.has(part, MeshInstance)) ctx.set(part, MeshInstance, { params, castShadows: f.gone < 0.6 });
  }
}
function see(ctx) {
  for (const f of everybody) {
    if (ctx.tick <= f.born) continue;
    const c = ctx.get(f.root, Character), was = f.fall;
    f.at = [...ctx.get(f.root, Transform).position];
    f.fall = c.velocity[1];
    f.grounded = c.grounded;
    if (f.grounded && was < -7) {
      burst(ctx, "dust", f.at, 10, 2);
      play(ctx, "step", f.at, 1.4);
    }
  }
}
export {
  act,
  alive,
  along,
  appear,
  before,
  everybody,
  hurt,
  look,
  natures,
  over,
  rest,
  see,
  send,
  stride,
  there,
  vanish
};
