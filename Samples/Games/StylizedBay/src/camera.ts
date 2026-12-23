import { Lens, Quat, Scalar, Transform, Vec3, defineComponent, defineSystem, f32, vec3, type StepContext } from "@haniya/engine";
import { LAMP_HEIGHT } from "./buildings";
import { LIGHTHOUSE, height } from "./terrain";
import { Boat, Game, Layer, Stage, game } from "./world";

export const Orbit = defineComponent("bay.Orbit", { yaw: f32(), pitch: f32(0.2), idle: f32(9), eye: vec3(), aim: vec3(), fov: f32(0.86), cut: f32(1) });

export function spawnCamera(ctx: StepContext) {
  const camera = ctx.spawn({ member: "camera" });
  ctx.add(camera, Transform);
  ctx.add(camera, Lens, { fovY: 0.86, near: 0.15, far: 900, layers: Layer.World });
  ctx.add(camera, Orbit);
  return camera;
}

defineSystem({
  name: "bay.camera", reads: [Game, Boat], writes: [Orbit, Transform, Lens], after: ["bay.feedback"],
  run(ctx: StepContext) {
    const now = game(ctx);
    if (!now) return;
    const { state } = now, orbit = ctx.get(state.camera, Orbit)!, boat = ctx.get(state.boat, Boat)!, hull = ctx.get(state.boat, Transform)!.position;
    const time = Number(ctx.tick) * ctx.dt;
    let eye: Vec3, aim: Vec3, fov = 0.86, ease = 7;
    if (state.stage === Stage.Title) {
      const sway = Math.sin(time * 0.11);
      eye = [9 + sway * 5, 4.4 + Math.sin(time * 0.17) * 0.5, -4 - sway * 2];
      aim = [-5 + sway * 2, 3.6, -40];
      fov = 0.78;
      orbit.yaw = boat.heading;
    } else if (state.stage === Stage.Finale) {
      const t = Scalar.smoothstep(0, 6, state.since);
      eye = [15 - 9 * t, 5 + 3 * t, 22 + 8 * t];
      aim = [LIGHTHOUSE[0] - 8, LIGHTHOUSE[1] + LAMP_HEIGHT * 0.52, LIGHTHOUSE[2]];
      fov = 0.92;
      ease = 1.4;
    } else {
      const [padX, padY] = [ctx.action("orbitX"), ctx.action("orbitY")];
      const dx = state.paused ? 0 : ctx.action("turnX") + padX * 2.6 * ctx.dt, dy = state.paused ? 0 : ctx.action("turnY") + padY * 1.7 * ctx.dt;
      orbit.idle = dx || dy ? 0 : orbit.idle + ctx.dt;
      orbit.yaw -= dx;
      orbit.pitch = Scalar.clamp(orbit.pitch + dy, -0.06, 1.15);
      if (orbit.idle > 2 && Math.abs(boat.speed) > 1) {
        // Left alone, it goes back behind the boat.
        const off = Math.atan2(Math.sin(boat.heading - orbit.yaw), Math.cos(boat.heading - orbit.yaw)), rate = Math.min(1, orbit.idle - 2) * 1.5;
        orbit.yaw += off * (1 - Math.exp(-rate * ctx.dt));
        orbit.pitch = Scalar.damp(orbit.pitch, 0.2, rate, ctx.dt);
      }
      const away = 8.4 + boat.effort * 1.5, flat = Math.cos(orbit.pitch) * away;
      aim = [hull[0], hull[1] + 1.75, hull[2]];
      eye = [aim[0] + Math.sin(orbit.yaw) * flat, aim[1] + Math.sin(orbit.pitch) * away, aim[2] + Math.cos(orbit.yaw) * flat];
      // Looks past the boat, to where it is going.
      aim = Vec3.addScaled(aim, [-Math.sin(orbit.yaw), 0, -Math.cos(orbit.yaw)], 3);
      fov = 0.86 + 0.1 * Math.max(0, boat.effort - 0.9);
      ease = 16;
    }
    eye[1] = Math.max(eye[1], height(eye[0], eye[2]) + 0.9, 0.7);
    if (orbit.cut > 0) { orbit.eye = eye; orbit.aim = aim; orbit.fov = fov; }
    // From one kind of shot to the next it glides instead of jumping.
    const settle = state.stage === Stage.Sailing || state.stage === Stage.Evening ? Scalar.lerp(1.6, ease, Scalar.smoothstep(0.6, 2.4, state.since)) : ease;
    const k = 1 - Math.exp(-settle * ctx.dt);
    orbit.eye = Vec3.lerp(orbit.eye, eye, k);
    orbit.aim = Vec3.lerp(orbit.aim, aim, k);
    orbit.fov = Scalar.damp(orbit.fov, fov, 3, ctx.dt);
    const shake = state.shake * state.shake * 0.3, shaken: Vec3 = [Math.sin(time * 61) * shake, Math.sin(time * 73 + 1) * shake, Math.sin(time * 53 + 2) * shake];
    ctx.set(state.camera, Transform, { position: Vec3.add(orbit.eye, shaken), rotation: Quat.look(Vec3.sub(orbit.aim, orbit.eye)) });
    ctx.set(state.camera, Lens, { fovY: orbit.fov });
    if (orbit.cut > 0) ctx.skipInterpolation(state.camera);
    ctx.set(state.camera, Orbit, { ...orbit, cut: 0 });
  },
});
