import { Lens, Quat, Scalar, Transform, Vec3 } from "@haniya/engine";
import { physics } from "./packages/@haniya/physics-jolt/index.js";
import { halfHeight, halfWidth } from "./draw";
import { hero } from "./hero";
import { flat, game, kept, turnTo } from "./state";
import { ARENA, BEACON } from "./summit";
import { height } from "./vale";
import { world } from "./world";
const camera = {
  e: void 0,
  eye: [0, 3, 0],
  turn: Quat.identity(),
  aim: [0, 0, 0],
  pitch: 0.22,
  away: 5,
  /** More from above where there is no room behind. */
  lift: 0,
  swing: 0,
  fov: 0.95,
  cut: true
};
const OTHERS = [[0.3, 0], [0.1, 0.6], [0.1, -0.6], [0.6, 0], [0.4, 1], [0.4, -1], [0.9, 0]];
function spawnCamera(ctx) {
  camera.e = ctx.spawn({ member: "camera" });
  ctx.setTransform(camera.e, {});
  ctx.add(camera.e, Lens, { fovY: 0.95, near: 0.08, far: 1100, layers: 1 });
}
function onScreen(ctx, at) {
  const p = Quat.rotate(Quat.invert(camera.turn), Vec3.sub(at, camera.eye)), half = halfHeight(ctx), k = half / Math.tan(camera.fov / 2);
  if (p[2] > -0.3) return null;
  const x = p[0] / -p[2] * k, y = p[1] / -p[2] * k;
  return Math.abs(x) < halfWidth(ctx) + 60 && Math.abs(y) < half + 60 ? [x, y] : null;
}
function cameraStep(ctx, dt) {
  const w = world, time = Number(ctx.tick) * ctx.dt;
  if (camera.e === void 0) return;
  let eye, aim, fov = 0.95, ease = 9;
  if (!w || !w.ready) return;
  const h = w.hero;
  if (game.stage === "title") {
    const x = 4.5 + 2 * Math.sin(time * 0.05), z = 77 - 3 * Math.sin(time * 0.037);
    eye = [x, height(x, z) + 1.7 + 0.25 * Math.sin(time * 0.21), z];
    aim = [9 + 3 * Math.sin(time * 0.043), 3.6, 40];
    fov = 0.8;
    ease = 2;
  } else if (game.stage === "ending" || game.stage === "end") {
    const t = game.stage === "end" ? 1 : Scalar.smoothstep(0, 15, game.since), a = 0.5 - 0.88 * t, r = 10 + 13 * t;
    eye = [BEACON.x + Math.sin(a) * r, ARENA.y + 2.2 + 2.2 * t * t, BEACON.z + Math.cos(a) * r + 3 * (1 - t)];
    aim = [BEACON.x, ARENA.y + 2.6 + 4.2 * t, BEACON.z + 4 * (1 - t)];
    fov = 0.9;
    ease = 1.6;
  } else {
    const speed = kept.settings.speed, dx = game.paused || game.stage !== "playing" ? 0 : ctx.action("turnX") * speed + ctx.action("orbitX") * 3 * ctx.dt * speed, dy = game.paused || game.stage !== "playing" ? 0 : ctx.action("turnY") * speed + ctx.action("orbitY") * 2 * ctx.dt * speed;
    const foe = hero.foe?.f, chest = [h.at[0], h.at[1] + (h.health > 0 ? 1.45 : 0.7), h.at[2]];
    if (foe) {
      const far = flat(foe.at, h.at), to2 = Math.atan2(h.at[0] - foe.at[0], h.at[2] - foe.at[2]);
      if (far > 0.7) hero.yaw += turnTo(hero.yaw, to2) * (1 - Math.exp(-7 * dt));
      camera.pitch = Scalar.damp(camera.pitch, foe.kind === "warden" ? 0.1 : 0.24, 5, dt);
    } else {
      hero.yaw -= dx;
      camera.pitch = Scalar.clamp(camera.pitch + dy, -0.45, 1.2);
    }
    const want = game.stage === "resting" ? 3.6 : foe?.kind === "warden" ? 7.6 : w.place.name === "barrow" ? 4.4 : 5.2;
    camera.aim = camera.cut ? chest : [Scalar.damp(camera.aim[0], chest[0], 18, dt), Scalar.damp(camera.aim[1], chest[1], 10, dt), Scalar.damp(camera.aim[2], chest[2], 18, dt)];
    const way = (up, side) => {
      const p = Math.min(1.3, camera.pitch + up), y = hero.yaw + side;
      return [Math.sin(y) * Math.cos(p), Math.sin(p), Math.cos(y) * Math.cos(p)];
    };
    const free = (up, side) => {
      const hit = physics.sweep({ sphere: 0.24 }, camera.aim, way(up, side), want, { layers: ["still"] });
      return hit ? Math.max(0.6, hit.distance) : want;
    };
    let best = [0, 0], most = free(0, 0);
    for (const o of OTHERS) {
      if (most > want * 0.6) break;
      if (o[1] && !foe) continue;
      const room2 = free(o[0], o[1]);
      if (room2 > most + 0.3) {
        most = room2;
        best = o;
      }
    }
    camera.lift = camera.cut ? best[0] : Scalar.damp(camera.lift, best[0], 5, dt);
    camera.swing = camera.cut ? best[1] : Scalar.damp(camera.swing, best[1], 5, dt);
    const out = way(camera.lift, camera.swing), room = free(camera.lift, camera.swing);
    camera.away = camera.cut || room < camera.away ? room : Scalar.damp(camera.away, room, 4, dt);
    eye = Vec3.addScaled(camera.aim, out, camera.away);
    aim = Vec3.addScaled(camera.aim, out, -4);
    if (foe) aim = Vec3.lerp(aim, [foe.at[0], foe.at[1] + foe.nature.tall * 0.55, foe.at[2]], 0.5);
    fov = 0.95 + (hero.swift > 6 ? 0.04 : 0);
    ease = 60;
  }
  const k = camera.cut ? 1 : 1 - Math.exp(-ease * ctx.dt), to = Quat.look(Vec3.normalize(Vec3.sub(aim, eye)));
  camera.eye = Vec3.lerp(camera.eye, eye, k);
  camera.turn = Quat.slerp(camera.turn, to, camera.cut ? 1 : 1 - Math.exp(-(ease > 20 ? 16 : ease) * ctx.dt));
  camera.fov = Scalar.damp(camera.fov, fov, 5, ctx.dt);
  const s = game.shake * game.shake * 0.16, shaken = [Math.sin(time * 67) * s, Math.sin(time * 79 + 1) * s, Math.sin(time * 59 + 2) * s];
  ctx.set(camera.e, Transform, { position: Vec3.add(camera.eye, shaken), rotation: camera.turn });
  ctx.set(camera.e, Lens, { fovY: camera.fov });
  if (camera.cut) {
    ctx.skipInterpolation(camera.e);
    camera.cut = false;
  }
}
export {
  camera,
  cameraStep,
  onScreen,
  spawnCamera
};
