// How a keeper moves. The host and the one who plays both compute this from the same inputs, so that one sees one's own steps at once.
import { HOME, move, turnTo } from "./isle";
import type { Keeper } from "./state";

export interface Input { seq: number; x: number; z: number; use: boolean; hit: boolean; /** The moment that was on the screen, as a tick of the host. */ seen: number }
export const SWING = 0.42, STRIKE = 0.12, SPEED = 4.3;
export const still = (seq = 0, seen = 0): Input => ({ seq, x: 0, z: 0, use: false, hit: false, seen });

export function walk(k: Keeper, i: Input, n: number, boots: number, dt: number): void {
  k.seq = i.seq;
  if (k.sea > 0) { k.sea = Math.max(0, k.sea - dt); k.pace = 0; k.swing = -1; if (k.sea === 0) { k.x = HOME[n]!.x; k.z = HOME[n]!.z; k.yaw = 0.6; } return; }
  if (k.swing >= 0) { k.swing += dt; if (k.swing > SWING) k.swing = -1; }
  if (k.stun > 0) { k.stun = Math.max(0, k.stun - dt); k.pace = 0; return; }
  if (i.hit && k.swing < 0 && k.load === 0) k.swing = 0;
  const wish = Math.min(1, Math.hypot(i.x, i.z)), speed = wish * SPEED * (1 + 0.14 * boots) * [1, 0.86, 0.3, 0.74][k.load]! * (k.swing >= 0 ? 0.45 : 1);
  k.pace += (speed - k.pace) * Math.min(1, 14 * dt);
  if (wish > 0.05) k.yaw = turnTo(0, k.yaw + turnTo(k.yaw, Math.atan2(i.x, i.z)) * Math.min(1, 16 * dt));
  if (wish > 0.05) { const step = (k.pace * dt) / Math.hypot(i.x, i.z); move(k, i.x * step, i.z * step, 0.35); }
}
