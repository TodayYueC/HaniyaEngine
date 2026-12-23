import { Quat, Scalar, Transform, Vec3, defineSystem, type StepContext } from "@haniya/engine";
import { DOCK, ROCKS, height } from "./terrain";
import { VILLAGE_PIER } from "./places";
import { Boat, Floating, Game, Stage, each, game, tell, Happened } from "./world";
import { sea } from "./waves";

/** What the boat cannot pass, as lines with a thickness: x, z, x, z, radius. */
const WALLS: readonly (readonly [number, number, number, number, number])[] = [
  [VILLAGE_PIER[0], VILLAGE_PIER[2], VILLAGE_PIER[0], VILLAGE_PIER[2] + 16.6, 1.5],
  [DOCK[0] + 1.8, DOCK[2], DOCK[0] + 15, DOCK[2], 1.4],
  [VILLAGE_PIER[0] + 3.1, VILLAGE_PIER[2] + 7.4, VILLAGE_PIER[0] + 3.1, VILLAGE_PIER[2] + 9.6, 0.9],
  [VILLAGE_PIER[0] - 3.2, VILLAGE_PIER[2] + 10.4, VILLAGE_PIER[0] - 3.2, VILLAGE_PIER[2] + 12.6, 0.9],
  [DOCK[0] + 7, DOCK[2] + 3, DOCK[0] + 9, DOCK[2] + 3, 0.9],
  ...ROCKS.map(([x, z, r]) => [x, z, x + r * 0.8, z + r * 0.35, r * 0.85] as const),
];
const HULL = 1.0;
/** Farther out the current turns boats back. */
export const EDGE = 82;

/** How deep a circle is inside something solid, and the way out. */
export function obstacle(x: number, z: number, radius: number): { depth: number; out: Vec3 } | undefined {
  let best: { depth: number; out: Vec3 } | undefined;
  for (const [ax, az, bx, bz, thick] of WALLS) {
    const dx = bx - ax, dz = bz - az, t = Scalar.clamp(((x - ax) * dx + (z - az) * dz) / (dx * dx + dz * dz), 0, 1);
    const away: Vec3 = [x - ax - dx * t, 0, z - az - dz * t], depth = thick + radius - Vec3.length(away);
    if (depth > 0 && (!best || depth > best.depth)) best = { depth, out: Vec3.normalize(away) };
  }
  const shallow = height(x, z) + 0.75;
  if (shallow > 0) {
    const e = 0.8, out = Vec3.normalize([height(x - e, z) - height(x + e, z), 0, height(x, z - e) - height(x, z + e)]);
    if (!best || shallow > best.depth) best = { depth: Math.min(shallow, 0.5), out };
  }
  return best;
}

/** Lies on the waves, tilted by them and by leaning into a turn. */
function rest(time: number, x: number, z: number, heading: number, lift: number, roll = 0, pitch = 0) {
  const { y, normal } = sea(x, z, time);
  const tilt = Quat.fromTo([0, 1, 0], Vec3.normalize(Vec3.lerp([0, 1, 0], normal, 0.8)));
  return { position: [x, y + lift, z] as Vec3, rotation: Quat.multiply(tilt, Quat.fromEuler(pitch, heading, roll)) };
}
export const START = { position: [1, 0, VILLAGE_PIER[2] + 15] as Vec3, heading: -Math.PI * 0.62 };

defineSystem({
  name: "bay.boat", reads: [Game], writes: [Boat, Floating, Transform, Happened], after: ["bay.game"],
  run(ctx: StepContext) {
    const now = game(ctx), time = Number(ctx.tick) * ctx.dt;
    each(ctx, Floating, id => {
      const place = ctx.get(id, Transform)!, float = ctx.get(id, Floating)!;
      ctx.set(id, Transform, rest(time, place.position[0], place.position[2], float.yaw, float.height));
    });
    if (!now || now.state.paused) return;
    const { state } = now, boat = ctx.get(state.boat, Boat)!, at = ctx.get(state.boat, Transform)!;
    let [x, , z] = at.position, { heading, speed, turn } = boat;
    const steering = state.stage === Stage.Sailing || state.stage === Stage.Evening;
    const push = steering ? ctx.action("forward") - 0.6 * ctx.action("back") : 0, side = steering ? ctx.action("left") - ctx.action("right") : 0;
    const boost = steering && ctx.action("boost") > 0 && push > 0 ? 1.55 : 1;
    speed = Scalar.damp(speed, push * 7.6 * boost, push === 0 ? 0.55 : 1.1, ctx.dt);
    // A rudder needs water that flows past it.
    turn = Scalar.damp(turn, side * 1.35 * Scalar.clamp(Math.abs(speed) / 3.5, 0.28, 1) * (speed < -0.2 ? -1 : 1), 3.2, ctx.dt);
    heading += turn * ctx.dt;
    const ahead: Vec3 = [-Math.sin(heading), 0, -Math.cos(heading)];
    x += ahead[0] * speed * ctx.dt;
    z += ahead[2] * speed * ctx.dt;
    const far = Math.hypot(x, z - 8) - EDGE;
    if (far > 0) {
      const back = far * 0.9 * ctx.dt, d = far + EDGE;
      x -= (x / d) * back * 3;
      z -= ((z - 8) / d) * back * 3;
    }
    let hurt = Math.max(0, boat.hurt - ctx.dt);
    for (const probe of [1.35, -1.2]) {
      const hit = obstacle(x + ahead[0] * probe, z + ahead[2] * probe, HULL * 0.75);
      if (!hit) continue;
      x += hit.out[0] * hit.depth;
      z += hit.out[2] * hit.depth;
      const into = -Vec3.dot(ahead, hit.out) * speed;
      if (into > 2.4 && hurt === 0) {
        hurt = 1.6;
        tell(ctx, "bump", [x + ahead[0] * probe, 0.4, z + ahead[2] * probe], Math.round(into * 10));
        speed *= -0.35;
      } else if (into > 0) speed *= 1 - 0.9 * Math.min(1, ctx.dt * 6);
    }
    ctx.set(state.boat, Boat, { heading, speed, turn, hurt, effort: Scalar.damp(boat.effort, Math.abs(speed) / 7.6, 4, ctx.dt) });
    ctx.set(state.boat, Transform, rest(time, x, z, heading, 0.17, turn * 0.16 * Math.min(1, speed / 5), 0.05 * Math.min(1.3, speed / 7.6)));
  },
});
