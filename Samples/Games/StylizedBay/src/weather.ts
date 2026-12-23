import { Light, MeshInstance, Quat, Scalar, Transform, Vec3, defineSystem, type RenderPassDesc, type StepContext } from "@haniya/engine";
import { LAMP_HEIGHT } from "./buildings";
import { MOTES, SPRAY, WAKE, resources, setGlow, setWake } from "./look";
import { DOCK, LIGHTHOUSE } from "./terrain";
import { VILLAGE_PIER } from "./places";
import { Boat, Dress, Game, Gull, Stage, each, game } from "./world";
import { Orbit } from "./camera";

export const LAMP: Vec3 = [LIGHTHOUSE[0], LIGHTHOUSE[1] + LAMP_HEIGHT, LIGHTHOUSE[2]];
/** Towards the sun: it sets in the south-west. */
export const sunAt = (day: number): Vec3 => Vec3.normalize([-0.72, Scalar.lerp(0.045, 0.46, day), 0.62]);

export function spawnLights(ctx: StepContext) {
  const sun = ctx.spawn({ member: "sun" }), lamp = ctx.spawn({ member: "lamp" }), beams = ctx.spawn({ member: "beams" });
  ctx.setTransform(sun, { rotation: Quat.look(Vec3.negate(sunAt(1))) });
  ctx.add(sun, Light, { kind: "directional", castShadows: true });
  ctx.setTransform(lamp, { position: LAMP });
  ctx.add(lamp, Light, { kind: "point", color: [1, 0.75, 0.42], intensity: 0, range: 60 });
  ctx.setTransform(beams, { position: LAMP });
  const [x, y, z] = VILLAGE_PIER;
  const spots: Vec3[] = [[x + 0.7, y + 2.3, z + 5.2], [x - 0.7, y + 2.3, z + 10.4], [x + 0.7, y + 2.3, z + 15.6], [DOCK[0] + 1.2, 3.2, DOCK[2] + 1.2], [DOCK[0] + 9, 3.2, DOCK[2] - 0.6]];
  for (const position of spots) {
    const light = ctx.spawn({ member: "pier light" });
    ctx.setTransform(light, { position });
    ctx.add(light, Light, { kind: "point", color: [1, 0.7, 0.36], intensity: 1.5, range: 9 });
  }
  return { sun, lamp, beams };
}

let painted = -1, started = false, wake: [number, number, number, number][] = [];

function atmosphere(ctx: StepContext): void {
  ctx.setAtmosphere({
    toneMap: "neutral", exposure: 1,
    sky: { mode: "none", shader: "sky" }, fog: { enabled: true, shader: "fog" },
    bloom: { enabled: true, threshold: 1.15, softKnee: 0.4, intensity: 0.06, iterations: 6 },
    ibl: { enabled: true, intensity: 0.5, envSize: 128, irradianceSize: 16, prefilterSize: 64 },
  });
}

function track(ctx: StepContext, x: number, z: number, heading: number, effort: number): void {
  const stern: [number, number, number, number] = [x + Math.sin(heading) * 1.9, z + Math.cos(heading) * 1.9, 0.5, Math.min(1, effort)];
  if (ctx.tick % 6n === 0n || !wake.length) wake = [stern, ...wake].slice(0, WAKE);
  else wake[0] = stern;
  const data = new Float32Array(WAKE * 4);
  wake.forEach((p, i) => {
    if (i) { p[2] += 0.55 * ctx.dt * (0.3 + p[3]); p[3] = Math.max(0, p[3] - 0.27 * ctx.dt); }
    data.set(p, i * 4);
  });
  setWake(ctx, data, wake.length);
}

defineSystem({
  name: "bay.weather", reads: [Boat, Orbit], writes: [Game, Light, Transform, MeshInstance, Gull, Dress], after: ["bay.camera"],
  run(ctx: StepContext) {
    const now = game(ctx);
    if (!now) return;
    const { state } = now, boat = ctx.get(state.boat, Boat)!, hull = ctx.get(state.boat, Transform)!, eye = ctx.get(state.camera, Transform)!.position, time = Number(ctx.tick) * ctx.dt;
    const { motes } = resources(ctx);
    if (!started) { started = true; painted = -1; atmosphere(ctx); }

    const change = Scalar.clamp(state.wantedDay - state.day, -0.09 * ctx.dt, 0.6 * ctx.dt), day = state.day + change;
    const beam = Scalar.damp(state.beam, state.stage === Stage.Finale && state.since > 1.2 || state.stage === Stage.Evening ? 1 : 0, 1.1, ctx.dt);
    ctx.set(now.id, Game, { day, beam });
    // The sky is only baked into light again while the sun moves.
    if (day !== painted) {
      ctx.set(state.sun, Transform, { rotation: Quat.look(Vec3.negate(sunAt(day))) });
      const golden: Vec3 = [1, 0.80, 0.55], red: Vec3 = [1, 0.42, 0.28];
      ctx.set(state.sun, Light, { color: Vec3.lerp(red, golden, Scalar.smoothstep(0, 0.6, day)), intensity: Scalar.lerp(0.6, 1.7, Scalar.smoothstep(0, 0.75, day)) });
    }
    if (day !== painted || Math.abs(beam - state.beam) > 1e-4) setGlow(ctx, day, Math.max(beam, state.delivered * 0.03));
    painted = day;
    ctx.set(state.lamp, Light, { intensity: 1.2 * beam + state.delivered * 0.05 });
    for (const [i, id] of ctx.children(state.beams).entries()) ctx.set(id, Transform, { scale: beam > 0.01 ? [1, 1, beam] : [0, 0, 0], rotation: Quat.fromAxisAngle([0, 1, 0], i * Math.PI) });
    ctx.set(state.beams, Transform, { rotation: Quat.fromEuler(-0.02, -time * 0.55, 0) });

    each(ctx, Gull, id => {
      const { radius, height, speed, phase, side } = ctx.get(id, Gull)!, a = phase + time * speed;
      if (side) {
        const flap = 0.12 + 0.34 * Math.sin(time * 6.5 + phase * 5) * Scalar.smoothstep(-0.2, 0.5, Math.sin(time * 0.5 + phase));
        ctx.set(id, Transform, { rotation: Quat.multiply(Quat.fromAxisAngle([0, 0, 1], side * flap), side < 0 ? Quat.fromAxisAngle([0, 0, 1], Math.PI) : [0, 0, 0, 1]) });
      } else ctx.set(id, Transform, { position: [6 + Math.cos(a) * radius, height + Math.sin(time * 0.4 + phase), -8 + Math.sin(a) * radius * 0.7], rotation: Quat.look([-Math.sin(a) * speed, 0, Math.cos(a) * speed * 0.7]) });
    });

    if (!state.paused) track(ctx, hull.position[0], hull.position[2], boat.heading, boat.effort);
    const lens = ctx.get(state.camera, Orbit)!, zoom = 1 / Math.tan(lens.fov / 2), wide = ctx.input.width / Math.max(1, ctx.input.height) || 16 / 9;
    const night = 1 - day, passes: RenderPassDesc[] = [
      {
        name: "motes.move", kind: "compute", slot: "beforeShadow", shader: "motes", dispatch: [Math.ceil(MOTES / 256), 1, 1], buffers: { motes: { buffer: motes, access: "readWrite" } },
        uniforms: {
          eye: [...eye, 0], boat: [...hull.position, boat.speed], heading: [-Math.sin(boat.heading), 0, -Math.cos(boat.heading), 0], lamp: [...LAMP, beam > 0.02 ? beam : 0],
          count: { type: "uint", value: MOTES }, spray: { type: "uint", value: SPRAY },
        },
      },
      { name: "outline", slot: "afterOpaque", shader: "outline", uniforms: { ink: [0.05, 0.035, 0.09, 0.8], reach: 120 } },
      {
        name: "motes", slot: "afterTransparent", shader: "motes_draw", draw: { vertices: 6, instances: MOTES }, blend: "additive", attachSceneDepth: true, depthTest: true, depthWrite: false, cull: "none",
        buffers: { motes }, uniforms: {
          warm: [1, Scalar.lerp(0.66, 0.86, day), Scalar.lerp(0.28, 0.6, day), 0.35 + 1.5 * night], spray: { type: "uint", value: SPRAY },
          pixel: 1 / (zoom * Math.max(1, ctx.input.height || 720)), zoom, aspect: wide,
        },
      },
    ];
    ctx.setRenderPipeline({ passes });
  },
});
