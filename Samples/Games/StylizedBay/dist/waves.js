import { Scalar, Vec3 } from "@haniya/engine";
import { height } from "./terrain";
const SHAPE = [[0.8, 0.6, 0.32, 0.15, 1.1], [-0.5, 0.866, 0.55, 0.09, 1.5], [0.96, -0.28, 1.1, 0.045, 2.1], [-0.7, -0.714, 1.9, 0.022, 2.9]];
function sea(x, z, time) {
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
export {
  sea
};
