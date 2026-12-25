import { Light2D, lights, Occluder2D, Sprite, SpriteAnimation, TileMap, tiles } from "./packages/@haniya/2d-kit/index.js";
import { Body, Collider, physics } from "./packages/@haniya/physics-box2d/index.js";
import { levels } from "./levels";
import { progress } from "./save";
import { play } from "./sounds";
let world = null;
const all = (kind) => world.beings.filter((b) => b.kind === kind && !b.gone);
const near = (a, b, x, y = x) => Math.abs(a.x - b.x) < x && Math.abs(a.y - b.y) < y;
const cell = (x, y) => tiles.get(world.map, "ground", Math.floor(x), Math.floor(y));
const solid = (x, y) => cell(x, y)?.solid ?? false;
function put(ctx, kind, home, look) {
  const e = ctx.spawn(), z = look.z ?? 1;
  world.made.add(e);
  ctx.setTransform(e, { position: [home.x, home.y, z] });
  ctx.add(e, Sprite, { image: look.image ?? "", flipX: look.flip ?? false, ...look.size && { size: look.size }, ...look.fill && { fill: look.fill }, glow: look.glow ?? 0, ...look.color && { color: look.color } });
  if (look.clip) ctx.add(e, SpriteAnimation, { clip: look.clip });
  let light;
  if (look.light) {
    light = e;
    ctx.add(e, Light2D, { color: look.light.color, radius: look.light.radius, intensity: look.light.intensity, shadows: look.light.shadows ?? true, on: look.light.on ?? true });
  }
  const being = { kind, e, home, ...light !== void 0 && { light }, x: home.x, y: home.y, vx: 0, vy: 0, on: false, since: 0, way: -1, health: 1, gone: false, state: "" };
  world.beings.push(being);
  return being;
}
function remove(ctx, b) {
  if (b.gone) return;
  b.gone = true;
  world.made.delete(b.e);
  ctx.destroy(b.e);
}
function burst(ctx, x, y, color, count = 10, speed = 5) {
  for (let i = 0; i < count; i++) {
    const angle = i / count * Math.PI * 2 + ctx.random("bits"), v = speed * (0.4 + 0.6 * ctx.random("bits"));
    const bit = put(ctx, "bit", { kind: "sign", x, y }, { image: "dot", z: 3, glow: 1, size: [0.12, 0.12], color: [...color, 1] });
    bit.vx = Math.cos(angle) * v;
    bit.vy = Math.sin(angle) * v + 2;
    bit.health = 0.35 + 0.35 * ctx.random("bits");
  }
}
const shake = (by) => {
  world.shake = Math.max(world.shake, by);
};
function leave(ctx) {
  if (!world) return;
  for (const e of world.made) ctx.destroy(e);
  world = null;
}
function enter(ctx, number) {
  leave(ctx);
  const level = levels[number], map = ctx.spawn();
  world = { level, number, map, beings: [], made: /* @__PURE__ */ new Set([map]), planks: [], ground: [], seconds: 0, shake: 0, ready: false };
  ctx.setTransform(map, { position: [0, 0, 0] });
  ctx.add(map, TileMap, { map: `level${number}` });
  lights.ambient(level.ambient);
  const still = (x, y, collider) => make(ctx, [x, y, 0], collider);
  level.rows.forEach((row, j) => {
    for (const m of row.matchAll(/=+/g)) {
      const e = still(m.index + m[0].length / 2, level.height - j - 0.12, { size: [m[0].length, 0.24], oneWay: true });
      world.planks.push(e);
    }
  });
  let crystal = 0;
  for (const t of level.things) {
    switch (t.kind) {
      case "lantern":
        put(ctx, "lantern", { ...t, y: t.y + 0.5 }, { image: "lantern-off", z: -0.2, light: { color: [1, 0.72, 0.36], radius: 9, intensity: 1.25, on: false } });
        break;
      case "crystal": {
        const id = `${number}/${crystal++}`;
        if (!progress.journey?.crystals.includes(id)) put(ctx, "crystal", t, { clip: "crystal/turn", glow: 0.7, light: { color: [0.4, 0.9, 1], radius: 2.4, intensity: 0.6, shadows: false } }).state = id;
        break;
      }
      case "mushroom":
        put(ctx, "mushroom", t, { image: "mushroom", z: -0.3, glow: 0.8, light: { color: [0.25, 0.85, 0.8], radius: 3.4, intensity: 0.75, shadows: false } });
        break;
      case "sign":
        put(ctx, "sign", t, { image: "sign", z: -0.3, glow: 0.35 });
        break;
      case "crate": {
        const b = put(ctx, "crate", t, { image: "crate" });
        ctx.add(b.e, Collider, { size: [0.96, 0.96], friction: 0.5, density: 1 });
        ctx.add(b.e, Body, { turns: false });
        ctx.add(b.e, Occluder2D, { size: [0.9, 0.9] });
        break;
      }
      case "plate":
        put(ctx, "plate", { ...t, y: t.y - 0.375 }, { image: "plate-up", z: 0.5 });
        break;
      case "door":
        door(ctx, t);
        break;
      case "platform": {
        const wide = t.wide ?? 3, b = put(ctx, "platform", t, { image: "lift", size: [wide, 0.5], fill: "tile" });
        ctx.add(b.e, Collider, { size: [wide, 0.3], center: [0, 0.1], friction: 0.9 });
        ctx.add(b.e, Body, { kind: "kinematic" });
        break;
      }
      case "gate":
        put(ctx, "gate", { ...t, y: t.y + 1 }, { image: "gate-shut", z: -0.4, light: { color: [1, 0.8, 0.45], radius: 6, intensity: 1.2, on: false } });
        break;
      case "shade":
        put(ctx, "shade", { ...t, y: t.y - 0.1 }, { clip: "shade/walk", glow: 0.35 });
        break;
      case "crawler":
        put(ctx, "crawler", { ...t, y: t.y - 0.19 }, { clip: "crawler/walk", glow: 0.15 }).health = 2;
        break;
      case "bat":
        put(ctx, "bat", t, { clip: "bat/fly", glow: 0.35 });
        break;
      case "great":
        put(ctx, "great", { ...t, y: t.y + 1.5 }, { image: "great-off", z: -0.6, light: { color: [1, 0.85, 0.55], radius: 30, intensity: 1.8, shadows: false, on: false } });
        break;
      case "boss":
        put(ctx, "boss", { ...t, y: 12 }, { clip: "hush/look", z: 2, glow: 0.7 }).health = 3;
        break;
      case "start":
        break;
    }
  }
}
function door(ctx, t) {
  const high = t.high ?? 1, b = put(ctx, "door", { ...t, y: t.y - 0.5 + high / 2 }, { image: "door", size: [1, high], fill: "tile", z: 0.4 });
  ctx.add(b.e, Collider, { size: [0.7, high] });
  ctx.add(b.e, Body, { kind: "kinematic" });
  ctx.add(b.e, Occluder2D, { size: [0.6, high] });
  return b;
}
function make(ctx, position, collider) {
  const e = ctx.spawn();
  world.made.add(e);
  ctx.setTransform(e, { position });
  ctx.add(e, Collider, collider);
  return e;
}
function settle(ctx) {
  const w = world;
  if (w.ready || !tiles.ready(w.map)) return w.ready;
  tiles.outlines(w.map, { layers: ["ground"] }).forEach(({ points, closed }, i) => {
    physics.putLine(`cave${w.number}.${i}`, points, closed);
    w.ground.push(make(ctx, [0, 0, 0], { baked: `cave${w.number}.${i}`, friction: 0.7 }));
  });
  return w.ready = true;
}
function throwSpark(ctx, x, y, vx, vy) {
  const s = put(ctx, "spark", { kind: "sign", x, y }, { image: "dot", z: 2.5, glow: 1.6, size: [0.26, 0.26], color: [1, 0.85, 0.4, 1], light: { color: [1, 0.75, 0.35], radius: 4.5, intensity: 1.1 } });
  ctx.add(s.e, Collider, { shape: "circle", size: [0.24, 0.24], bounce: 0.55, friction: 0.2, density: 0.2 });
  ctx.add(s.e, Body, { velocity: [vx, vy], gravity: 0.7, bullet: true });
  play(ctx, "throw");
}
export {
  all,
  burst,
  cell,
  door,
  enter,
  leave,
  near,
  put,
  remove,
  settle,
  shake,
  solid,
  throwSpark,
  world
};
