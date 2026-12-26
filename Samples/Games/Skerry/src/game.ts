// The order of everything in a step, and how a game begins and ends.
import { defineSystem, Lens, Light, MeshInstance, Quat, Transform, Vec3, type EntityId, type StepContext } from "@haniya/engine";
import { halfWidth, spawnInterface } from "./draw";
import { drawEffects } from "./effects";
import { hudStep } from "./hud";
import { DOOR } from "./isle";
import { files, kept, save } from "./kept";
import { think } from "./mate";
import { menu, menuStep } from "./menu";
import { Party, PORT } from "./party";
import { Rules } from "./rules";
import { airs, setAir, towards, type Air } from "./scene";
import { sing } from "./sounds";
import { NIGHTS, OLD, type State } from "./state";
import { build, hear, show, view } from "./view";

const qualities = [{ scale: 0.62, shadows: 1024, bloom: false, taa: false, rain: 0.35 }, { scale: 0.85, shadows: 1024, bloom: true, taa: false, rain: 0.7 }, { scale: 1, shadows: 2048, bloom: true, taa: false, rain: 1 }] as const;
export const FOV = 0.72;
export const game = { party: null as Party | null, /** Behind the title. */ idle: new Rules(3), /** Played by the computer: haniya preview . -- --watch */ watch: false, problem: "" as Party["problem"], camera: undefined as EntityId | undefined, eye: [0, 16, 15] as Vec3, turn: Quat.identity() };
let sun: EntityId, air: Air = airs.dusk, set = "", past = "", said = "";

export function applySettings(ctx: StepContext): void {
  const s = kept.settings, q = qualities[s.quality];
  ctx.setRenderSettings({ renderScale: q.scale, antialias: { fxaa: true, taa: q.taa }, shadows: { enabled: true, resolution: q.shadows, cascades: 1, distance: 60 } });
  ctx.setBus("music", { gain: s.music }); ctx.setBus("effects", { gain: s.effects }); ctx.setWindow({ fullscreen: s.fullscreen }); set = "";
}
const rules = (ctx: StepContext, go: boolean): Rules => { const j = go ? kept.journey : null, seed = Math.floor(ctx.random("game") * 2 ** 31); return j ? new Rules(seed, j.night, j.gifts, j.home) : new Rules(seed); };
export function begin(ctx: StepContext, how: "alone" | "host" | "join", go = false, address = "", port = PORT): void {
  game.problem = ""; past = ""; menu.open = false; menu.page = "first"; menu.row = 0;
  game.party = how === "join" ? Party.join(ctx.net, address, kept.key) : how === "host" ? Party.host(ctx.net, rules(ctx, go), port) : Party.alone(ctx.net, rules(ctx, go));
  if (how === "join" && address !== kept.address) { kept.address = address; save(); }
}
export function leave(problem: Party["problem"] = ""): void { game.party?.close(); game.party = null; game.problem = problem; game.idle = new Rules(3); }

/** After a night was won the host can go on from there another day. */
function remember(s: State): void {
  const now = `${s.stage}${s.night}`;
  if (now === past) return;
  past = now;
  if (s.stage === "dawn") { kept.journey = { night: s.night, gifts: [...s.gifts], home: s.home }; save(); }
  if (s.stage === "night" && s.night > 0) { kept.journey = { night: s.night, gifts: [...s.gifts], home: s.home }; save(); }
  if (s.stage === "won") { kept.journey = null; kept.best = Math.max(kept.best, s.home); save(); }
}
function arguments_(ctx: StepContext): void {
  const all = ctx.input.launch.arguments, after = (name: string) => all[all.indexOf(name) + 1];
  game.watch = all.includes("--watch");
  if (all.includes("--join")) begin(ctx, "join", false, after("--join") ?? "");
  else if (all.includes("--host")) begin(ctx, "host", false, "", Number(after("--host")) || PORT);
  else if (all.includes("--alone")) begin(ctx, "alone");
}

function look(ctx: StepContext, s: State): void {
  const time = Number(ctx.tick) * ctx.dt, p = game.party, me = s.keepers[p?.me ?? 0], wide = halfWidth(ctx) / 640;
  let eye: Vec3 = [11 + Math.sin(time * 0.07) * 2.5, 3.4 + Math.sin(time * 0.19) * 0.3, 16.5], aim: Vec3 = [-8.5, 3.3, -3], ease = 1.6;
  if (p?.begun) {
    const x = me.sea > 0 ? DOOR.x : me.x, z = me.sea > 0 ? DOOR.z : me.z, back = Math.max(1, 1.18 / wide);
    aim = [x * 0.4, 0.6, z * 0.5 - 2.4]; eye = [aim[0] * 0.96, 15.4 * back, aim[2] + 16.4 * back]; ease = 3.2;
    if (s.stage === "won") { const t = Math.min(1, s.since / 8); eye = Vec3.lerp(eye, [10, 5, 17], t); aim = Vec3.lerp(aim, [-1, 3.4, -4], t); }
  }
  const k = ctx.tick < 3n ? 1 : 1 - Math.exp(-ease * ctx.dt), to = Quat.look(Vec3.normalize(Vec3.sub(aim, eye)));
  game.eye = Vec3.lerp(game.eye, eye, k); game.turn = Quat.slerp(game.turn, to, k);
  const j = view.shake * view.shake * 0.14;
  ctx.set(game.camera!, Transform, { position: Vec3.add(game.eye, [Math.sin(time * 71) * j, Math.sin(time * 83 + 1) * j, 0]), rotation: game.turn });
}
function weather(ctx: StepContext, s: State): void {
  const goal = s.stage === "night" || s.stage === "dark" ? airs.night : s.stage === "shore" ? airs.dusk : airs.dawn, part = s.stage === "night" && s.since > NIGHTS[s.night]! - 7 ? 0.3 : 0;
  air = towards(air, part ? towards(airs.night, airs.dawn, 0.35) : goal, ctx.tick < 3n ? 1 : 1 - Math.exp(-0.9 * ctx.dt));
  const now = [air.strength, air.top[1] * 8, air.storm, air.edge[0]].map((v) => Math.round(v * 150)).join();
  if (now !== set) { set = now; setAir(ctx, air, qualities[kept.settings.quality].bloom, 5.5 * Math.max(0.7, ctx.input.height / 1080) * qualities[kept.settings.quality].scale); }
  ctx.set(sun, Transform, { rotation: Quat.look(Vec3.negate(air.sun)) }); ctx.set(sun, Light, { color: [...air.light], intensity: air.strength });
}

defineSystem({
  name: "skerry", phase: "PreGame", reads: [], writes: [Transform, MeshInstance, Light, Lens],
  run(ctx: StepContext) {
    if (ctx.tick === 0n) {
      ctx.setUniforms({ bright: 0, surge: [1, 0, 0, -1] }); setAir(ctx, air, true, 5);
      game.camera = ctx.spawn({ member: "camera" }); ctx.setTransform(game.camera, { position: game.eye }); ctx.add(game.camera, Lens, { fovY: FOV, near: 0.3, far: 220, layers: 1 });
      sun = ctx.spawn({ member: "sun" }); ctx.setTransform(sun, {}); ctx.add(sun, Light, { kind: "directional", castShadows: true, intensity: 0 });
      spawnInterface(ctx); build(ctx);
    }
    files(ctx, () => { applySettings(ctx); arguments_(ctx); });
    if (!kept.ready || ctx.tick === 0n) return;
    const before = menu.open;
    menuStep(ctx);
    if (ctx.input.closing) game.party?.close();  // Tells the other one.
    const p = game.party;
    if (p) {
      const s = p.state, blocked = before || menu.open, x = blocked ? 0 : ctx.action("right") - ctx.action("left"), z = blocked ? 0 : ctx.action("down") - ctx.action("up");
      if (p.online || !menu.open) p.update(ctx.dt, game.watch ? think(s, p.me, 0, true) : { x, z, use: !blocked && ctx.actionPressed("use"), hit: !blocked && ctx.actionPressed("hit") }); else p.events = [];
      if (p.problem) { console.log(`left: ${p.problem}`); leave(p.problem); }
      else {
        // What both sides have to agree about, for who compares their logs.
        const { stage, night, ships, home } = p.state, now = p.waiting ? "waiting" : stage === "night" || stage === "shore" ? `${stage} ${night}` : `${stage} ${night} ${ships.join("")} ${home}`;
        if (p.online && now !== said) console.log(said = now);
        if (p.rules) remember(p.rules.state);
        hear(ctx, p.events);
      }
    } else game.idle.state.tick++;
    const s = (game.party ?? { state: game.idle.state }).state, still = !!game.party && !game.party.online && menu.open;
    show(ctx, s, still ? 0 : ctx.dt, game.party?.begun ? [true, true] : [false, false]);
    weather(ctx, s); look(ctx, s);
    sing(ctx, s.stage !== "night" ? "shore" : s.foes.some((f) => f.kind === OLD) ? "old" : "night", 0.18 + 0.32 * air.storm);
    hudStep(ctx, s);
    drawEffects(ctx, [game.eye[0], 6, game.eye[2] - 13], game.turn, still ? 0 : ctx.dt, { rain: Math.round(air.rain * qualities[kept.settings.quality].rain), wind: [3.5, 0, 1], colour: [0.32, 0.44, 0.48], ink: air.ink, wide: Math.max(1, (ctx.input.height / 900) * qualities[kept.settings.quality].scale) });
    if (game.party?.begun) { ctx.metric("home", s.home); ctx.metric("night", s.night); ctx.metric("stage", ["shore", "night", "dawn", "won", "dark"].indexOf(s.stage)); ctx.metric("fuel", s.fuel); }
  },
});
