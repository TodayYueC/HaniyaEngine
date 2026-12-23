import { Scalar, Vec3 } from "@haniya/engine";
import { height } from "./terrain";

// Direction x and z, waves per metre, height; speed. Keep in step with Shaders/water.slang.
const SHAPE = [[0.8, 0.6, 0.32, 0.15, 1.1], [-0.5, 0.866, 0.55, 0.09, 1.5], [0.96, -0.28, 1.1, 0.045, 2.1], [-0.7, -0.714, 1.9, 0.022, 2.9]] as const;

/** Height of the sea and its normal at a place, for everything that floats. */
export function sea(x: number, z: number, time: number): { y: number; normal: Vec3 } {
  const calm = 0.25 + 0.75 * Scalar.smoothstep(0, 3.5, -height(x, z));
  let y = 0, dx = 0, dz = 0;
  for (const [ax, az, k, size, speed] of SHAPE) {
    const phase = (ax * x + az * z) * k + time * speed;
    y += Math.sin(phase) * size;
    dx += Math.cos(phase) * k * ax * size;
    dz += Math.cos(phase) * k * az * size;
  }
  return { y: y * calm, normal: Vec3.normalize([-dx * calm, 1, -dz * calm]) };
}
