// What comes out of the sea: crabs that eat the oil, shades that chill whoever they touch, and the old crab whose shell has to be got around.
import { DOOR, far, inland, move, shore, turnTo, type Spot } from "./isle";
import type { Rules } from "./rules";
import { CRAB, OLD, SHADE, type Foe, type FoeKind, type Keeper } from "./state";

const SPEEDS = [1.75, 2.05, 1.5] as const, SIZES = [0.42, 0.4, 1.15] as const;
export const reachOf = (kind: FoeKind): number => SIZES[kind];
export function emerge(g: Rules, kind: FoeKind): void {
  const a = kind === OLD ? 0.9 : g.random.float(-0.4, Math.PI + 0.4), at = shore(a, kind === SHADE ? -0.5 : -0.12);
  g.state.foes.push({ id: g.next(), kind, x: at.x, z: at.z, yaw: Math.atan2(-at.x, -at.z), health: [1, 2, 9][kind]!, act: 0, time: 0 });
  if (kind === OLD) g.tell("old", at);
}
const awake = (k: Keeper) => k.sea === 0;
function go(f: Foe, to: Spot, speed: number, turning: number, dt: number): void {
  let x = to.x - f.x, z = to.z - f.z;
  // Around the tower, not through it.
  if (f.z < -1 && Math.abs(f.x) < 4.5 && to.z > -1.5 && f.kind !== SHADE) { x = f.x < 0 ? -4 - f.x : 4 - f.x; z = 1.4; }
  f.yaw = turnTo(0, f.yaw + Math.max(-turning * dt, Math.min(turning * dt, turnTo(f.yaw, Math.atan2(x, z)))));
  const slow = Math.max(0.15, Math.cos(turnTo(f.yaw, Math.atan2(x, z))));
  move(f, Math.sin(f.yaw) * speed * slow * dt, Math.cos(f.yaw) * speed * slow * dt, SIZES[f.kind], true);
}
export function chill(g: Rules, k: Keeper, seconds: number): void { g.drop(k); k.stun = Math.max(k.stun, seconds); k.swing = -1; }

function crab(g: Rules, f: Foe, dt: number): void {
  const near = g.state.keepers.find((k) => awake(k) && k.stun === 0 && far(k, f) < 0.95);
  if (near && f.time > 1.6) { f.time = 0; chill(g, near, 0.45); g.tell("pinch", near); }
  if (far(f, DOOR) > 1) { f.act = 0; go(f, DOOR, SPEEDS[CRAB], 5, dt); } else { f.act = 1; g.state.fuel = Math.max(0, g.state.fuel - 2.6 * dt); }
}
function shade(g: Rules, f: Foe, dt: number): void {
  if (f.act === 4) { const away = shore(Math.atan2(f.z, f.x), -0.6); go(f, away, 3.4, 6, dt); if (f.time > 2.6) { f.act = 0; f.time = 0; } return; }
  const near = g.state.keepers.filter(awake).sort((a, b) => far(a, f) - far(b, f))[0];
  if (!near) return;
  // They do not like the light.
  go(f, near, SPEEDS[SHADE] * (g.state.fuel > 70 ? 0.72 : 1), 3, dt);
  if (near.stun === 0 && far(near, f) < 0.8) { chill(g, near, 1.5); g.tell("chill", near); f.act = 4; f.time = 0; }
}
function old(g: Rules, f: Foe, dt: number): void {
  const near = g.state.keepers.filter(awake).sort((a, b) => far(a, f) - far(b, f))[0], to = near && far(near, f) < 7 ? near : DOOR;
  if (f.act === 2) { if (f.time > 0.75) { f.act = 3; f.time = 0; const at = ahead(f, 1.5); g.tell("slam", at); for (const k of g.state.keepers) if (awake(k) && far(k, at) < 1.7) { chill(g, k, 1.1); g.tell("pinch", k); } } return; }
  if (f.act === 3) { if (f.time > 1) { f.act = 0; f.time = 0; } return; }
  if (near && far(near, f) < 2.5 && Math.abs(turnTo(f.yaw, Math.atan2(near.x - f.x, near.z - f.z))) < 0.7 && f.time > 0.7) { f.act = 2; f.time = 0; return; }
  if (to === DOOR && far(f, DOOR) < 1.9) { f.act = 1; g.state.fuel = Math.max(0, g.state.fuel - 4 * dt); } else { f.act = 0; go(f, to, SPEEDS[OLD], 1.15, dt); }
}
export const ahead = (f: { x: number; z: number; yaw: number }, by: number): Spot => ({ x: f.x + Math.sin(f.yaw) * by, z: f.z + Math.cos(f.yaw) * by });
export function foesStep(g: Rules, dt: number): void {
  for (const f of g.state.foes) {
    f.time += dt;
    if (f.act === 5) { move(f, Math.sin(f.yaw) * -7 * dt, Math.cos(f.yaw) * -7 * dt, 0.1, true); continue; }
    [crab, shade, old][f.kind]!(g, f, dt);
  }
  g.state.foes = g.state.foes.filter((f) => !(f.act === 5 && f.time > 0.55));
}
/** The staff comes down: what stands where it fell a moment ago, as the one who swung it saw it. */
export function strike(g: Rules, k: Keeper, seen: readonly Pick<Foe, "id" | "x" | "z">[], long: number): void {
  let any = false;
  for (const f of g.state.foes) {
    const at = seen.find((s) => s.id === f.id) ?? f, d = far(k, at) - SIZES[f.kind];
    if (f.act === 5 || d > 1.35 + 0.35 * long || (d > 0.2 && Math.abs(turnTo(k.yaw, Math.atan2(at.x - k.x, at.z - k.z))) > 1.15)) continue;
    any = true;
    if (f.kind === OLD && Math.abs(turnTo(f.yaw, Math.atan2(k.x - f.x, k.z - f.z))) < 1.75) { g.tell("clank", f); continue; }
    f.health--; g.tell(f.health > 0 ? "hit" : f.kind === OLD ? "oldgone" : "gone", f);
    if (f.health <= 0) { f.act = 5; f.time = 0; f.yaw = Math.atan2(k.x - f.x, k.z - f.z); k.felled++; } else if (f.kind === SHADE) { f.act = 4; f.time = 1.2; }
  }
  if (!any) g.tell("swing", k);
}
export const drowned = (f: Foe): boolean => f.kind === CRAB && inland(f.x, f.z) > -0.05;
