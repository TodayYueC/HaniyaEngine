// Shows a state: who stands where and does what. It decides nothing, so it is the same for the host, a guest and one who plays alone.
import { Light, MeshInstance, Quat, Transform, Vec3, type ContentNode, type EntityId, type StepContext } from "@haniya/engine";
import { burst } from "./effects";
import { BELL, DOOR, GIFTS, height, LAMP } from "./isle";
import { models } from "./models";
import type { Event } from "./rules";
import { looks, REEF, SEA } from "./scene";
import { play, type SoundName } from "./sounds";
import { NIGHTS, OLD, SHADE, SHIPS, WARNING, WASH, type Foe, type Keeper, type State } from "./state";

interface Puppet { root: EntityId; parts: EntityId[]; born: bigint; step: number; seen: boolean }
const keepers: Puppet[] = [], foes = new Map<number, Puppet>(), cargo = new Map<number, EntityId>(), ships: EntityId[] = [], gifts: EntityId[] = [];
let bell: EntityId | undefined, flame: EntityId, lamp: EntityId, beams: EntityId, ringing = 0;
export const view = { shake: 0, /** What is drawn of the lamp, following the oil. */ glow: 0.6 };
const NOWHERE: Vec3 = [0, -60, 0];

function thing(ctx: StepContext, mesh: ContentNode, position: Vec3, parent?: EntityId, look = looks.plain): EntityId {
  const e = ctx.spawn();
  ctx.setTransform(e, { position }); if (parent !== undefined) ctx.setParent(e, parent);
  ctx.add(e, MeshInstance, { mesh: ctx.mesh(mesh), material: ctx.material(look), ...(look === looks.beam && { castShadows: false }) });
  return e;
}
const puppet = (ctx: StepContext, at: Vec3): Puppet => { const root = ctx.spawn(); ctx.setTransform(root, { position: at }); return { root, parts: [], born: ctx.tick, step: 0, seen: true }; };
const SCALE = 1.16;
export function build(ctx: StepContext): void {
  for (const n of [0, 1] as const) {
    const p = puppet(ctx, NOWHERE), body = thing(ctx, models[`coat${n}`], [0, 0, 0], p.root);
    p.parts = [body, thing(ctx, models[`sleeve${n}`], [0.25, 1.08, 0], body), thing(ctx, models[`staff${n}`], [-0.25, 1.08, 0], body), thing(ctx, models.leg, [0.11, 0.46, 0], p.root), thing(ctx, models.leg, [-0.11, 0.46, 0], p.root)];
    const light = ctx.spawn(); ctx.setTransform(light, { position: [0, 1.5, 0.8] }); ctx.setParent(light, p.root); ctx.add(light, Light, { kind: "point", color: [1, 0.66, 0.32], intensity: 1.7, range: 6.5 });
    keepers.push(p);
  }
  const y = height(LAMP.x, LAMP.z);
  bell = thing(ctx, models.bell, [BELL.x + 0.6, height(BELL.x, BELL.z) + 2.02, BELL.z]);
  flame = thing(ctx, models.flame, [LAMP.x, y + 7.25, LAMP.z]);
  lamp = ctx.spawn(); ctx.setTransform(lamp, { position: [LAMP.x, y + 9.5, LAMP.z + 2] }); ctx.add(lamp, Light, { kind: "point", color: [1, 0.7, 0.36], intensity: 1, range: 26 });
  beams = ctx.spawn(); ctx.setTransform(beams, { position: [LAMP.x, y + 7.25, LAMP.z] });
  for (const turn of [0, Math.PI]) { const f = thing(ctx, models.fan, [0, 0, 0], beams, looks.beam); ctx.setTransform(f, { rotation: Quat.fromEuler(0, turn, 0) }); }
  for (let i = 0; i < 3; i++) { ships.push(thing(ctx, models.ship, NOWHERE)); const at = GIFTS[i]!; thing(ctx, models.table, [at.x, height(at.x, at.z) + 0.1, at.z]); gifts.push(thing(ctx, [models.boots, models.hook, models.wick][i]!, NOWHERE)); }
}

const arm = (raise: number, out = 0): Quat => Quat.fromEuler(-raise, 0, out);
function keeper(ctx: StepContext, s: State, n: 0 | 1, dt: number, here: boolean): void {
  const k: Keeper = s.keepers[n], p = keepers[n]!, time = s.tick / 60, [body, left, right, legL, legR] = p.parts as [EntityId, EntityId, EntityId, EntityId, EntityId];
  if (k.sea > 0 || !here) { ctx.set(p.root, Transform, { position: NOWHERE }); p.seen = false; return; }
  if (!p.seen) { p.seen = true; ctx.skipInterpolation(p.root); }
  const before = Math.floor(p.step / Math.PI);
  p.step += k.pace * dt * 2.9;
  if (Math.floor(p.step / Math.PI) !== before && k.pace > 1) { play(ctx, "step", 0.25); burst(ctx, "dust", [k.x, height(k.x, k.z) + 0.05, k.z], 2, 0.5); }
  const go = Math.min(1, k.pace / 3), swing = Math.sin(p.step) * 0.75 * go, lift = k.load > 0, shiver = k.stun > 0 ? Math.sin(time * 60) * 0.05 : 0;
  ctx.set(p.root, Transform, { position: [k.x + shiver, height(k.x, k.z) + 0.02, k.z], rotation: Quat.fromEuler(0, k.yaw, 0), scale: [SCALE, SCALE, SCALE] });
  let raise = 0.35 - swing * 0.35, turn = 0;
  if (k.swing >= 0) { const t = k.swing / 0.42, cut = t < 0.28 ? t / 0.28 : 1, back = t > 0.6 ? (t - 0.6) / 0.4 : 0; raise = 1.45 - back * 1.1; turn = (1.25 - 2.6 * cut * cut) * (1 - back); }
  ctx.set(body, Transform, { position: [0, Math.abs(Math.sin(p.step)) * 0.05 * go + Math.sin(time * 2 + n) * 0.008 - (k.stun > 0 ? 0.06 : 0), 0], rotation: Quat.fromEuler(0.12 * go + (k.stun > 0 ? 0.3 : 0), turn * 0.3, Math.sin(p.step) * 0.05 * go) });
  ctx.set(left, Transform, { rotation: lift ? arm(k.load === 1 ? 2.5 : 1.3, 0.1) : arm(0.1 + swing, 0.12) }); ctx.set(right, Transform, { rotation: Quat.multiply(Quat.fromEuler(0, turn, 0), arm(lift && k.load > 1 ? 1.1 : raise, -0.1)) });
  ctx.set(legL, Transform, { rotation: arm(-Math.sin(p.step) * 0.8 * go) }); ctx.set(legR, Transform, { rotation: arm(Math.sin(p.step) * 0.8 * go) });
}
function foe(ctx: StepContext, f: Foe, time: number, dt: number): void {
  const old = f.kind === OLD, y = Math.max(SEA + 0.1, height(f.x, f.z)); let p = foes.get(f.id);
  if (!p) {
    p = puppet(ctx, [f.x, y, f.z]); foes.set(f.id, p);
    if (f.kind === SHADE) p.parts = [thing(ctx, models.shade, [0, 0, 0], p.root)];
    else { p.parts = [thing(ctx, old ? models.old : models.crab, [0, 0, 0], p.root, looks.legs), ...[1, -1].map((x) => thing(ctx, old ? models.oldClaw : models.claw, [x * 0.36, 0.3, 0.24], p!.root))]; }
    burst(ctx, f.kind === SHADE ? "mist" : "foam", [f.x, 0, f.z], old ? 40 : 14, old ? 5 : 3);
  }
  p.seen = true;
  if (p.born === ctx.tick) return;
  const size = old ? 2.9 : f.kind === SHADE ? 1.12 : 1.05, thrown = f.act === 5 ? f.time / 0.55 : 0, sideways = f.kind === SHADE || old ? 0 : 0.5;
  ctx.set(p.root, Transform, { position: [f.x, y + (f.kind === SHADE ? 0.12 + Math.sin(time * 3 + f.id) * 0.08 : 0) + Math.sin(thrown * Math.PI) * (old ? 0.6 : 1.3), f.z], rotation: Quat.fromEuler(old ? thrown * 1.4 : -thrown * 5, f.yaw + sideways + Math.sin(time * 9 + f.id) * (f.act === 1 ? 0.1 : 0.04), 0), scale: [size, size, size] });
  if (f.kind === SHADE) { ctx.set(p.parts[0]!, MeshInstance, { params: [0, Math.min(0.95, thrown * 1.2), 0, 0] }); if (ctx.random("effects") < dt * 5) burst(ctx, "mist", [f.x, y + 0.2, f.z], 1, 0.4); return; }
  const up = f.act === 2 ? Math.min(1, f.time / 0.4) * 1.5 : f.act === 3 ? Math.max(-0.35, 1.5 - f.time * 18) : f.act === 1 ? 0.3 + 0.3 * Math.sin(time * 16) : 0.25 + 0.12 * Math.sin(time * 5 + f.id);
  for (const [i, side] of [1, -1].entries()) ctx.set(p.parts[1 + i]!, Transform, { rotation: Quat.fromEuler(-up, side * (f.act === 1 ? 0.1 : 0.35), 0) });
}

export function show(ctx: StepContext, s: State, dt: number, here: readonly [boolean, boolean]): void {
  const time = s.tick / 60;
  for (const n of [0, 1] as const) keeper(ctx, s, n, dt, here[n]);
  for (const p of foes.values()) p.seen = false;
  for (const f of s.foes) foe(ctx, f, time, dt);
  for (const [id, p] of foes) if (!p.seen) { ctx.destroy(p.root); foes.delete(id); }
  const left = new Set(cargo.keys());
  for (const c of s.cargo) {
    left.delete(c.id);
    const y = c.by ? (c.barrel ? 0.95 : 1.62) : c.barrel ? 0.42 : 0.12, k = c.by ? s.keepers[c.by === 2 ? 1 : 0] : undefined, between = c.by === 3 ? Math.atan2(s.keepers[1].x - s.keepers[0].x, s.keepers[1].z - s.keepers[0].z) + Math.PI / 2 : 0;
    const at: Vec3 = [c.x, height(c.x, c.z) + y, c.z], rotation = Quat.fromEuler(0, c.by === 3 ? between : k ? k.yaw + (c.barrel ? 0 : 0.3) : c.id * 1.7, 0), e = cargo.get(c.id);
    if (e === undefined) { cargo.set(c.id, thing(ctx, c.barrel ? models.barrel : models.wood, at)); burst(ctx, "foam", [c.x, 0.3, c.z], 10, 2.4); } else ctx.set(e, Transform, { position: at, rotation });
  }
  for (const id of left) { ctx.destroy(cargo.get(id)!); cargo.delete(id); }

  // The lamp: how much oil there is, is how far one sees.
  const lit = s.stage === "night" ? s.fuel / 100 : s.stage === "dark" ? 0 : s.stage === "shore" ? 0.7 : 0.5, flicker = 1 + 0.05 * Math.sin(time * 13) * Math.sin(time * 7.7) + (lit < 0.35 ? 0.12 * Math.sin(time * 31) : 0);
  view.glow += (lit - view.glow) * Math.min(1, dt * 2.5);
  const g = view.glow * flicker, y = height(LAMP.x, LAMP.z);
  ctx.set(lamp, Light, { intensity: 0.12 + 1.9 * g, range: 15 + 16 * view.glow }); const size = 0.35 + 0.9 * Math.min(1, g); ctx.set(flame, Transform, { position: [LAMP.x, y + 7.25, LAMP.z], scale: [size, size, size] });
  ctx.set(beams, Transform, { rotation: Quat.fromEuler(0, time * 0.55, 0) }); ctx.setUniforms({ bright: s.stage === "dawn" || s.stage === "won" ? 0.05 : Math.max(0, g - 0.08) * 0.5 });
  ringing = Math.max(0, ringing - dt); if (bell !== undefined) ctx.set(bell, Transform, { rotation: Quat.fromEuler(0, 0, Math.sin(time * 9) * 0.55 * Math.min(1, ringing)) });
  const out: [number, number, number, number] = [Math.cos(s.side), Math.sin(s.side), s.wave >= 0 && s.wave < WARNING + 0.5 ? Math.min(1, s.wave * 2) : 0, s.wave >= WARNING - 0.45 ? Math.min(1, (s.wave - WARNING + 0.45) / (WASH + 0.45)) : -1];
  ctx.setUniforms({ surge: out });
  for (let i = 0; i < 3; i++) {
    ship(ctx, s, i, time);
    const at = GIFTS[i]!; ctx.set(gifts[i]!, Transform, { position: s.stage === "dawn" ? [at.x, height(at.x, at.z) + 0.5 + 0.08 * Math.sin(time * 2 + i), at.z] : NOWHERE, rotation: Quat.fromEuler(0, time * 0.7 + i, 0), scale: [1.35, 1.35, 1.35] });
  }
  view.shake = Math.max(0, view.shake - dt * 2);
}
/** From the left behind the island; past the reef, or on it. */
function ship(ctx: StepContext, s: State, i: number, time: number): void {
  const long = NIGHTS[Math.min(2, s.night)]!, t = s.stage === "night" ? s.since - SHIPS[i]! * long : 99, lost = s.ships[i] === 2;
  if (t < -14 || t > (lost ? 9 : 12)) { ctx.set(ships[i]!, Transform, { position: NOWHERE }); return; }
  const x = REEF.x - 2.4 + (lost ? Math.min(t, 0.25) : t) * 3, sink = lost ? Math.max(0, t) : 0;
  ctx.set(ships[i]!, Transform, { position: [x, SEA + 0.15 + 0.2 * Math.sin(time * 1.3 + i) - sink * 0.32, REEF.z + (lost || t < 0 ? 0 : -t * 0.4)], rotation: Quat.fromEuler(0.06 * Math.sin(time) + sink * 0.09, lost || t < 0 ? 0 : 0.13, 0.07 * Math.sin(time * 1.1 + i) - Math.min(0.5, sink * 0.12)) });
}

const heard: Partial<Record<Event["what"], SoundName>> = { swing: "swing", hit: "hit", gone: "crack", clank: "clank", pinch: "hurt", chill: "chill", slam: "slam", take: "take", drop: "drop", feed: "feed", gift: "gift", bell: "bell", warn: "warn", wave: "wave", swept: "splash", ship: "far", horn: "horn", wreck: "wreck", old: "roar", oldgone: "roar", night: "night", dawn: "gift", won: "won", dark: "wreck" };
export function hear(ctx: StepContext, events: readonly Event[]): void {
  for (const { what, x, z } of events) {
    const at: Vec3 = [x, height(x, z) + 0.5, z], sound = heard[what];
    if (sound) play(ctx, sound);
    if (what === "hit" || what === "clank") burst(ctx, "spark", at, 10, 4);
    if (what === "gone" || what === "oldgone") { burst(ctx, "chip", at, what === "gone" ? 12 : 60, 4.5); burst(ctx, "spark", at, 6, 4); }
    if (what === "pinch") burst(ctx, "chip", at, 5, 3); if (what === "chill") burst(ctx, "mist", at, 16, 1.6);
    if (what === "slam") { burst(ctx, "dust", at, 26, 4, 0.1, 0.8); burst(ctx, "foam", at, 14, 4); view.shake = 0.8; }
    if (what === "feed") { burst(ctx, "oil", [DOOR.x, 1.6, DOOR.z - 0.6], 22, 1.8); burst(ctx, "oil", [LAMP.x, 8, LAMP.z], 26, 3); }
    if (what === "wave") view.shake = 1; if (what === "swept") burst(ctx, "foam", at, 34, 5);
    if (what === "warn" || what === "bell") ringing = 2.4; if (what === "gift") burst(ctx, "oil", at, 16, 1.5);
    if (what === "wreck") burst(ctx, "foam", [REEF.x - 1.5, 0.3, REEF.z], 60, 5);
  }
}
