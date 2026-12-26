// What happens when: opening places, falling, resting, the end, and the order of everything in a step.
import { defineSystem, Lens, Light, MeshInstance, Scalar, Transform, Vec3, type EntityId, type StepContext } from "@haniya/engine";
import { Body, Character, physics } from "@haniya/physics-jolt";
import { Agent, nav } from "@haniya/navigation-recast";
import { Animator } from "@haniya/animation-gltf";
import { camera, cameraStep, spawnCamera } from "./camera";
import { spawnInterface } from "./draw";
import { drawEffects, forget, weather } from "./effects";
import { act, alive, appear, everybody, rest, see, send, there, vanish } from "./fighters";
import { foesStep, newFoe } from "./foes";
import { hero, heroStep, vigorOf } from "./hero";
import { hudStep } from "./hud";
import { airs, blend, dress, setAir, sunTurn, type Air } from "./looks";
import { menuStep } from "./menu";
import { beacon, bringToLife } from "./places";
import { noShots, shotsStep } from "./shots";
import { listen, sing } from "./sounds";
import { did, files, flat, game, journey, kept, newJourney, save, type PlaceName } from "./state";
import { places, setWorld, world } from "./world";

physics.configure({ layers: ["still", "prop", "people", "gone", "edge"], apart: [["gone", "people"], ["gone", "gone"]] });
nav.mesh("people", { radius: 0.45, height: 1.8, climb: 0.45, slope: 0.9 });
nav.mesh("large", { radius: 0.75, height: 2.5, climb: 0.45, slope: 0.9 });

/** From low to highest. */
const qualities = [
  { scale: 0.5, coarse: 3, shadows: { resolution: 1024, cascades: 1, distance: 22 }, taa: false, bloom: false, detail: 0.3 },
  { scale: 0.8, coarse: 1.5, shadows: { resolution: 1024, cascades: 3, distance: 60 }, taa: true, bloom: true, detail: 0.6 },
  { scale: 1, coarse: 1, shadows: { resolution: 2048, cascades: 3, distance: 80 }, taa: true, bloom: true, detail: 1 },
  { scale: 1, coarse: 1, shadows: { resolution: 4096, cascades: 4, distance: 130 }, taa: true, bloom: true, detail: 1.5 },
] as const;
let sun: EntityId, lantern: EntityId | undefined, air: Air = airs.vale, shown = "", going: PlaceName | undefined, /** Where one stood safely a moment ago. */ firm: Vec3[] = [], sinceFirm = 0;
export function applySettings(ctx: StepContext): void {
  const s = kept.settings, q = qualities[s.quality];
  ctx.setRenderSettings({ renderScale: q.scale, levelOfDetail: q.coarse, antialias: { taa: q.taa, fxaa: !q.taa }, shadows: { enabled: world?.place.name !== "barrow", ...q.shadows }, ambient: [0.2, 0.22, 0.28] });
  ctx.setUniforms({ fineness: s.quality === 0 ? 0 : 1 });
  ctx.setBus("music", { gain: s.music }); ctx.setBus("effects", { gain: s.effects }); ctx.setWindow({ fullscreen: s.fullscreen }); shown = "";
}

function open(ctx: StepContext, name: PlaceName): void {
  setWorld(undefined); noShots(); forget(); lantern = undefined; hero.foe = null; hero.deed = null; firm = [];
  setWorld({ place: places[name], scene: ctx.scenes.open(name, { replace: "all" }), seconds: 0, ready: false, hero: undefined!, foes: [], deeds: [], parts: [], marks: [], fires: new Map() });
}
export function start(ctx: StepContext, fresh: boolean): void { if (fresh || !kept.journey) kept.journey = newJourney(); save(); game.go("moving"); going = journey().place; void ctx; }
/** On to the next place. */
export function travel(name: PlaceName): void { const j = journey(); j.place = name; j.hearth = -1; save(); game.go("moving"); going = name; }
export function toTitle(): void { save(); game.paused = false; game.go("moving"); going = undefined; }
/** Up from the fire: those who were freed stand there once more. */
export function rise(ctx: StepContext): void {
  const w = world!, h = w.hero;
  for (const o of [...w.foes]) { vanish(ctx, o.f); }
  w.foes = foesOf(ctx); hero.foe = null; rest(h); game.go("playing"); save();
}
const foesOf = (ctx: StepContext) => world!.place.spots.filter((s) => !(s.group === "hall" && did("hall")) && !(s.kind === "warden" && did("warden"))).map((s, i) => newFoe(ctx, s, i));

function arrive(ctx: StepContext): void {
  const w = world!, j = kept.journey, title = going === undefined && game.stage === "title", at = !title && j && j.hearth >= 0 ? w.place.hearths[j.hearth]! : w.place.start;
  w.hero = appear(ctx, "wayfarer", [...at], w.place.facing, w.scene.root); w.hero.health = w.hero.most = title ? 100 : vigorOf();
  lantern = ctx.spawn(); ctx.setTransform(lantern, { position: [-0.35, 1.1, 0.35] }); ctx.setParent(lantern, w.hero.root); ctx.add(lantern, Light, { kind: "point", color: [1, 0.62, 0.3], intensity: w.place.name === "vale" ? 0.6 : 1.7, range: 9 });
  if (!title) { j!.flasks = Math.max(j!.flasks, 3 + (did("chest") ? 1 : 0)); w.foes = foesOf(ctx); bringToLife(ctx, w); }
  hero.yaw = w.place.facing - Math.PI; hero.breath = 100; camera.pitch = 0.2; camera.cut = true;
  applySettings(ctx); sing(ctx, w.place.name); w.ready = true;
}
/** Opens what comes next when all is dark, and lets light in when it is there. */
function stage(ctx: StepContext, dt: number): void {
  game.since += dt; game.saying -= dt; game.shake = Math.max(0, game.shake - dt * 1.9);
  const w = world, h = w?.ready ? w.hero : undefined, there_ = h !== undefined && there(ctx, h);
  if (game.stage === "moving" && game.dark >= 1) {
    if (going) { open(ctx, going); going = undefined; game.go("playing"); } else { open(ctx, "vale"); game.go("title"); }
    return;
  }
  if (w && !w.ready && w.scene.state === "open") { nav.settle(); arrive(ctx); return; }
  const dark = game.stage === "moving" || !there_ || w!.seconds < 0.25 || (game.stage === "fallen" && game.since > 3) || (game.stage === "ending" && game.since > 17);
  game.dark = Scalar.clamp(game.dark + (dark ? dt * 2.2 : -dt * 1.6), 0, 1);
  if (!h || !w) return;
  if (game.stage === "resting" && game.since > 0.8 && h.health < h.most) h.health = Math.min(h.most, h.health + 80 * dt);
  if (game.stage === "resting") journey().flasks = 3 + (did("chest") ? 1 : 0);
  if (game.stage === "playing") {
    journey().seconds += dt;
    if (!alive(h)) { journey().falls++; journey().embers = Math.floor(journey().embers * 0.75); game.go("fallen"); save(); return; }
    // Whoever falls into the depth climbs out where they last stood.
    if (h.at[1] < w.place.floor) {
      h.health -= 30;
      if (h.health > 0) { ctx.set(h.root, Transform, { position: firm[0] ?? w.place.start }); ctx.skipInterpolation(h.root); ctx.set(h.root, Character, { velocity: [0, 0, 0] }); game.dark = 1; camera.cut = true; h.white = 1; rest(h); }
      else { h.health = 0; act(h, "Die"); }
    } else if ((sinceFirm += dt) > 0.25 && h.grounded && !h.act) {
      sinceFirm = 0;
      const steady = [[1, 0], [-1, 0], [0, 1], [0, -1]].every(([x, z]) => { const hit = physics.raycast([h.at[0] + x! * 0.9, h.at[1] + 0.6, h.at[2] + z! * 0.9], [0, -1, 0], 1.5, { layers: ["still"], still: true }); return hit !== null; });
      if (steady && (!firm.length || flat(firm.at(-1)!, h.at) > 0.6)) { firm.push([h.at[0], h.at[1] + 0.05, h.at[2]]); if (firm.length > 3) firm.shift(); }
    }
  }
  if (game.stage === "fallen" && game.dark >= 1) { open(ctx, journey().place); game.go("playing"); }
  if (game.stage === "ending" && game.since > 16) { journey().over = true; save(); game.go("end"); }
}

/** The light of the place, and of the morning that the beacon brings. */
function light(ctx: StepContext): void {
  const w = world;
  if (!w) return;
  const t = w.place.name === "summit" ? Scalar.smoothstep(0.25, 1, beacon.on) : 0, name = w.place.name, now = `${name}|${Math.round(t * 200)}`;
  if (now !== shown) { shown = now; air = t > 0 ? blend(airs.summit, airs.dawn, t) : airs[name]; setAir(ctx, air, qualities[kept.settings.quality].bloom); }
  ctx.setTransform(sun, { rotation: sunTurn(air) }); ctx.set(sun, Light, { color: [...air.light], intensity: air.strength });
  weather.kind = name === "vale" ? 1 : name === "barrow" ? 2 : 3; weather.amount = name === "vale" ? 260 : name === "barrow" ? 500 : 5200 * (1 - 0.85 * t); weather.wind = name === "summit" ? [3.6 * (1 - t), 0, 1.4] : name === "vale" ? [1.3, 0, 0.5] : [0.05, 0, 0.03];
}

defineSystem({
  name: "cairn.play", phase: "PreGame", reads: [], writes: [Transform, MeshInstance, Light, Lens, Character, Agent, Animator, Body],
  run(ctx: StepContext) {
    files(ctx, () => { applySettings(ctx); open(ctx, "vale"); });
    if (ctx.tick === 0n) { ctx.setUniforms({ heroAt: [0, 0, 0, 1], fineness: 1 }); dress(ctx); spawnCamera(ctx); spawnInterface(ctx); sun = ctx.spawn({ member: "sun" }); ctx.setTransform(sun, {}); ctx.add(sun, Light, { kind: "directional", castShadows: true, intensity: 0 }); }
    if (!kept.ready) return;
    const real = ctx.dt, dt = game.paused || game.still > 0 ? 0 : real; game.still -= real;
    ctx.setWindow({ mouseLocked: game.stage === "playing" && !game.paused });
    menuStep(ctx); stage(ctx, game.paused ? 0 : real);
    const w = world;
    if (w?.ready && there(ctx, w.hero)) {
      w.seconds += dt; see(ctx); listen(w.hero.at);
      if (!game.paused) { heroStep(ctx, dt); foesStep(ctx, dt); for (const part of w.parts) part(ctx, dt); shotsStep(ctx, dt); }
      send(ctx, dt); hold(ctx, dt === 0);
    }
    light(ctx); hudStep(ctx);
  },
});
let held = false;
/** Clips stand still together with everybody. */
function hold(ctx: StepContext, still: boolean): void { if (still === held) return; held = still; for (const f of everybody) if (there(ctx, f)) ctx.set(f.body, Animator, { speed: still ? 0 : 1 }); }

defineSystem({
  name: "cairn.show", phase: "PostGame", after: ["animation.update"], reads: [], writes: [Transform, Lens],
  run(ctx: StepContext) {
    if (!kept.ready) return;
    cameraStep(ctx, game.paused || game.still > 0 ? 0 : ctx.dt);
    if (world?.ready) ctx.setUniforms({ heroAt: [...(game.stage === "title" || game.stage === "ending" || game.stage === "end" ? camera.eye : camera.aim), 1] });
    drawEffects(ctx, camera.eye, camera.turn, game.paused || game.still > 0 ? 0 : ctx.dt, qualities[kept.settings.quality].detail);
  },
});
