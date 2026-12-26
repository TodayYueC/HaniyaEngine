// What the places do: fires, the bridge, the stones, the door, blades, bars, falling steps, the beacon.
import { Light, MeshInstance, Quat, Scalar, Transform, Vec3, type EntityId, type StepContext, type Vec4Tuple } from "@haniya/engine";
import { Character } from "@haniya/physics-jolt";
import { BLADES, HALL, STEPS, TORCH, TORCHES } from "./barrow";
import { burst } from "./effects";
import { act, alive, hurt } from "./fighters";
import { wake } from "./foes";
import { travel } from "./game";
import { hero } from "./hero";
import { play } from "./sounds";
import { did, doFor, flat, game, journey, save } from "./state";
import { ARENA, BEACON } from "./summit";
import { BRIDGE, DOOR, height, lying, RAISED, STONES, WINCH } from "./vale";
import { object, world, type World } from "./world";

const glow = (ctx: StepContext, e: EntityId, much: number, color: readonly [number, number, number] = [1, 1, 1]): void => ctx.set(e, MeshInstance, { tint: [color[0] * much, color[1] * much, color[2] * much, 1] as Vec4Tuple });
const turn = (ctx: StepContext, e: EntityId, x: number, y: number, z: number): void => ctx.set(e, Transform, { rotation: Quat.fromEuler(x, y, z) });
const place = (ctx: StepContext, e: EntityId, y: number): void => { const at = ctx.get(e, Transform)!.position; ctx.set(e, Transform, { position: [at[0], y, at[2]] }); };
function lamp(ctx: StepContext, at: Vec3, color: [number, number, number], intensity: number, range: number): EntityId {
  const e = ctx.spawn(); ctx.setTransform(e, { position: at }); ctx.setParent(e, world!.scene.root!); ctx.add(e, Light, { kind: "point", color, intensity, range }); return e;
}
const FIRE: [number, number, number] = [1, 0.52, 0.2];
/** Something that happens over some seconds once it is asked for, or is so from the start. */
function course(seconds: number, begun: boolean, run: (ctx: StepContext, t: number) => void): { start(): void; step(ctx: StepContext, dt: number): void; readonly done: boolean } {
  let t = begun ? 1 : -1;
  return { start() { if (t < 0) t = 0; }, get done() { return t >= 1; }, step(ctx, dt) { if (t < 0) return; if (t < 1 || begun) { begun = false; t = Math.min(1, t + dt / seconds); run(ctx, t); } } };
}

export function bringToLife(ctx: StepContext, w: World): void {
  w.place.hearths.forEach((stand, i) => fire(w, i, stand));
  ({ vale: valley, barrow: tomb, summit: mountain })[w.place.name](ctx, w);
}
function fire(w: World, i: number, stand: Vec3): void {
  const key = `${w.place.name}.${i}`; let light: EntityId | undefined, wait = 0;
  w.parts.push((ctx, dt) => {
    if (!journey().lit.includes(key)) return;
    const root = object(`hearth${i}`), at = ctx.get(root, Transform)!.position;
    if (!light) { glow(ctx, object(`hearth${i}/coals`), 0.9, [1, 0.5, 0.35]); light = lamp(ctx, [at[0], at[1] + 0.8, at[2]], FIRE, 2.4, 11); return; }
    if ((wait -= dt) < 0) { wait = 0.07; burst(ctx, "ember", [at[0], at[1] + 0.25, at[2]], 1, 0.5, [0, 0.8, 0], 0.5); burst(ctx, "flame", [at[0], at[1] + 0.22, at[2]], 4, 0.4, [0, 0.9, 0], 0.4); ctx.set(light, Light, { intensity: 2.2 + 0.4 * Math.sin(w.seconds * 11) * Math.sin(w.seconds * 7.3) }); }
  });
  w.deeds.push({ at: stand, reach: 2.4, what: "rest", open: () => !w.foes.some((o) => o.awake && alive(o.f) && flat(o.f.at, stand) < 14), run(ctx) {
    const j = journey(), new_ = !j.lit.includes(key);
    if (new_) { j.lit.push(key); play(ctx, "fire"); game.say("hearth", 3); }
    j.hearth = i; act(w.hero, "Kneel", 1, 0.3); game.go("resting"); save();
  } });
}

function valley(_ctx: StepContext, w: World): void {
  const fall = course(1.5, did("bridge"), (ctx, t) => {
    // It drops, and springs back a little.
    const a = t < 0.62 ? 1 - (t / 0.62) ** 2.4 : 0.05 * Math.abs(Math.sin((t - 0.62) * 13)) * (1 - t) * 2.6;
    turn(ctx, object("bridge"), lying() + (RAISED - lying()) * a, 0, 0); turn(ctx, object("winch"), 0, -0.9, 0);
    if (Math.abs(t - 0.62) < 0.006) { play(ctx, "slam"); game.shake = 0.5; for (let i = 0; i < 5; i++) burst(ctx, "dust", [BRIDGE.x - 1.6 + i * 0.8, height(BRIDGE.x, BRIDGE.z - 8) + 0.2, BRIDGE.z - 6.6], 8, 2.6); }
  });
  const post = { at: [WINCH[0], height(...WINCH), WINCH[1]] as Vec3, reach: 0.7, hit(ctx: StepContext) { if (did("bridge")) return false; doFor("bridge"); fall.start(); play(ctx, "wood"); play(ctx, "grind"); game.say("bridge"); burst(ctx, "dust", [post.at[0], post.at[1] + 1.2, post.at[2]], 12, 2.5); return true; } };
  w.marks.push(post);
  const door = course(3.4, did("stone0") && did("stone1"), (ctx, t) => { place(ctx, object("door"), 0.35 - 4.2 * Scalar.smoothstep(0, 1, t)); if (t < 1) { game.shake = Math.max(game.shake, 0.12); burst(ctx, "dust", [DOOR[0] - 1.6 + ctx.random("effects") * 3.2, 0.5, DOOR[1] - 0.8], 1, 1); } });
  STONES.forEach(([x, z], i) => {
    const name = `stone${i}`, front = i ? -0.8 : 0.7, at: Vec3 = [x + Math.sin(front) * 1.5, height(x, z), z + Math.cos(front) * 1.5]; let light: EntityId | undefined, on = 0;
    w.deeds.push({ at, reach: 2, what: "wake", open: () => !did(name) && !w.foes.some((o) => o.spot.group === (i ? "east" : "west") && alive(o.f)), run(ctx) {
      act(w.hero, "Touch"); doFor(name); play(ctx, "stone"); burst(ctx, "ember", [at[0], at[1] + 1.8, at[2]], 60, 3, [0, 0.6, 0], 0.8);
      if (did("stone0") && did("stone1")) { door.start(); game.say("door", 6); play(ctx, "grind"); } else game.say("stone", 5);
    } });
    w.parts.push((ctx, dt) => {
      if (!did(name) || on >= 1) return;
      on = Math.min(1, on + dt / 1.6); glow(ctx, object(`${name}/rune`), 0.05 + 1.4 * on); glow(ctx, object(`rune${i}`), 0.05 + 1.4 * on);
      if (!light) light = lamp(ctx, [at[0], at[1] + 2, at[2]], [1, 0.72, 0.35], 4, 9);
    });
  });
  w.deeds.push({ at: [DOOR[0], 0.4, DOOR[1] + 0.6], reach: 2.6, what: "enter", open: () => did("stone0") && did("stone1") && door.done, run: () => travel("barrow") });
  w.parts.push((ctx, dt) => { fall.step(ctx, dt); door.step(ctx, dt); });
}

function tomb(ctx: StepContext, w: World): void {
  w.parts.push((ctx) => BLADES.forEach((z, i) => {
    const a = 1.05 * Math.sin(w.seconds * (1.9 + i * 0.22) + i * 1.4), h = w.hero, last = 1.05 * Math.sin((w.seconds - ctx.dt) * (1.9 + i * 0.22) + i * 1.4);
    turn(ctx, object(`blade${i}`), 0, 0, a);
    if (Math.abs(h.at[2] - z) < 0.42 && Math.abs(h.at[0] - Math.sin(a) * 3.7) < 1) hurt(ctx, h, 24, [h.at[0] - Math.sign(Math.cos(w.seconds * (1.9 + i * 0.22) + i * 1.4)), h.at[1], z], 7);
    if (a * last <= 0 && a !== last) play(ctx, "swing", [0, 1, z], 0.8);
  }));
  let flicker = 0;
  w.parts.push((ctx, dt) => {
    if ((flicker += dt) < 0.05) return;
    flicker = 0;
    TORCHES.forEach(([x, y, z, to, strong], i) => {
      // Only what is near sheds light; every light costs time on each pixel that it could reach.
      const far = flat([x, y, z], w.hero.at), much = 1 - Scalar.smoothstep(13, 19, far);
      ctx.set(object(`torch${i}/light`), Light, { intensity: TORCH * strong * much, range: much > 0 ? 12 : 0.01 });
      if (far < 22) burst(ctx, "flame", [x + Math.sin(to) * 0.21, y + 0.3, z + Math.cos(to) * 0.21], 1, 0.25, [0, 0.8, 0], 0.07);
    });
    if (flat([0, 0, -45], w.hero.at) < 30) burst(ctx, "flame", [0, 1.9, -45], 5, 0.7, [0, 1.2, 0], 1, 2.4);
  });
  let shut = 0, open = did("hall") ? 1 : 0, last = "";
  w.parts.push((ctx, dt) => {
    const inside = w.hero.at[2] < HALL.from - 2.5 && w.hero.at[2] > HALL.to, living = w.foes.some((o) => o.spot.group === "hall" && alive(o.f)), closed = !did("hall") && living && (shut > 0 || inside) && alive(w.hero);
    if (closed && last !== "shut") { last = "shut"; wake(ctx, "hall"); game.say("shut", 3); play(ctx, "grind"); play(ctx, "clang"); }
    if (!living && !did("hall")) { doFor("hall"); game.say("open", 3); play(ctx, "grind"); }
    shut = Scalar.clamp(shut + (closed ? dt * 3 : -dt * 0.8), 0, 1); open = Scalar.clamp(open + (did("hall") ? dt * 0.6 : 0), 0, 1);
    place(ctx, object("bars0"), -4.9 * (1 - shut)); place(ctx, object("bars1"), 4.9 * Scalar.smoothstep(0, 1, open));
  });
  let lid = did("chest") ? 1 : -1;
  w.deeds.push({ at: [16.4, 0, -44.5], reach: 1.5, what: "take", open: () => !did("chest"), run(ctx) { doFor("chest"); lid = 0; act(w.hero, "Touch"); journey().embers += 90; journey().flasks++; game.say("spared", 4); play(ctx, "wood"); play(ctx, "stone", undefined, 0.6); save(); } });
  w.parts.push((ctx, dt) => { if (lid >= 0) { lid = Math.min(1, lid + dt * 1.4); turn(ctx, object("chest/lid"), -1.7 * Scalar.smoothstep(0, 1, lid), 0, 0); if (lid < 1 && lid > 0.3) burst(ctx, "ember", [17.2, 0.7, -44.5], 1, 1.2, [0, 1, 0], 0.4); } });
  STEPS.forEach(([x, z], i) => {
    const e = object(`step${i}`); let time = -1;
    w.parts.push((ctx, dt) => {
      if (time < 0) { if (ctx.get(w.hero.root, Character)!.ground === e) { time = 0; play(ctx, "wood", [x, 3, z], 0.6); burst(ctx, "dust", [x, 2.4, z], 6, 1); } return; }
      time += dt;
      const down = time < 0.75 ? 0 : time < 3.4 ? Math.min(12, 9 * (time - 0.75) ** 2) : 12 * (1 - Scalar.smoothstep(3.4, 4.6, time)), shiver = time < 0.75 ? 0.035 * Math.sin(time * 70) : 0;
      ctx.set(e, Transform, { position: [x + shiver, 2.65 - down, z] });
      if (time > 4.6) time = -1;
    });
  });
  w.deeds.push({ at: [0, 3, -92], reach: 2.2, what: "enter", open: () => true, run: () => travel("summit") });
  void ctx;
}

/** How bright the beacon burns, for the end. */
export const beacon = { on: 0 };
function mountain(_ctx: StepContext, w: World): void {
  let wall = 0, light: EntityId | undefined; beacon.on = 0;
  const top: Vec3 = [BEACON.x, ARENA.y + 5.2, BEACON.z];
  w.parts.push((ctx, dt) => {
    const warden = w.foes.find((o) => o.f.kind === "warden"), fight = warden !== undefined && warden.awake && alive(warden.f);
    if (warden && !alive(warden.f) && !did("warden")) doFor("warden");
    wall = Scalar.clamp(wall + (fight ? dt * 1.4 : -dt * 0.6), 0, 1); place(ctx, object("wall"), ARENA.y - 7 + 7 * Scalar.smoothstep(0, 1, wall));
    if (wall > 0 && wall < 1) burst(ctx, "snow", [(ctx.random("effects") - 0.5) * 11, ARENA.y + 0.2, ARENA.z + ARENA.r + 1], 2, 2);
    if (game.stage !== "ending" && game.stage !== "end") return;
    if (game.since > 1.2) beacon.on = Math.min(1, beacon.on + dt / 5);
    if (beacon.on === 0) return;
    if (!light) { light = lamp(ctx, [top[0], top[1] + 2, top[2] + 2.6], FIRE, 1, 45); play(ctx, "beacon"); return; }
    glow(ctx, object("beacon/bowl/coals"), 1.1 * Math.min(1, beacon.on * 4), [1, 0.5, 0.35]);
    ctx.set(light, Light, { intensity: 8 * beacon.on * (1 + 0.12 * Math.sin(w.seconds * 13) * Math.sin(w.seconds * 8)) });
    burst(ctx, "flame", top, Math.round(2 + 9 * beacon.on), 1.8, [0, 1.6, 0], 1.7, 3 + 5 * beacon.on); burst(ctx, "ember", top, Math.round(1 + 4 * beacon.on), 3.6, [0, 1.6, 0], 2.4, 1.6);
  });
  w.deeds.push({ at: [BEACON.x, ARENA.y, BEACON.z + 6], reach: 2.6, what: "light", open: () => did("warden"), run() { act(w.hero, "Touch", 0.6); w.hero.yaw = Math.PI; hero.foe = null; game.go("ending"); } });
}
