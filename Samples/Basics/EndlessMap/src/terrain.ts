// The shape of the land: only numbers in and out, so that the game and background tasks can both use it.
import { defineTask, transfer } from "@haniya/engine";

export const SIZE = 48, CELLS = 64;  // Metres and squares along one side of a piece.

/** 0 to 1 at every point with whole numbers, the same for the same seed. */
function dot(x: number, z: number, seed: number): number {
  let h = Math.imul(x, 374761393) + Math.imul(z, 668265263) + Math.imul(seed, 974634777);
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  return ((h ^ (h >>> 16)) >>> 0) / 4294967296;
}
function noise(x: number, z: number, seed: number): number {
  const x0 = Math.floor(x), z0 = Math.floor(z), fx = x - x0, fz = z - z0;
  const u = fx * fx * (3 - 2 * fx), v = fz * fz * (3 - 2 * fz);
  const near = dot(x0, z0, seed) * (1 - u) + dot(x0 + 1, z0, seed) * u;
  const far = dot(x0, z0 + 1, seed) * (1 - u) + dot(x0 + 1, z0 + 1, seed) * u;
  return near * (1 - v) + far * v;
}

export function heightAt(x: number, z: number, seed: number): number {
  let height = 0, size = 90, tall = 26;
  for (let octave = 0; octave < 6; octave++, size *= 0.47, tall *= 0.45) height += (noise(x / size, z / size, seed + octave) - 0.5) * tall;
  return height;
}

export interface Piece { positions: Float32Array; normals: Float32Array; colors: Float32Array; indices: Uint32Array; trees: Float32Array }

/** One piece of the land with the places of its trees: far too much work for one step of the game. */
export const MakePiece = defineTask("piece", ({ cx, cz, seed }: { cx: number; cz: number; seed: number }): Piece => {
  const side = CELLS + 1, step = SIZE / CELLS;
  const positions = new Float32Array(side * side * 3), normals = new Float32Array(side * side * 3), colors = new Float32Array(side * side * 4);
  for (let i = 0, z = 0; z < side; z++) for (let x = 0; x < side; x++, i++) {
    const wx = cx * SIZE + x * step, wz = cz * SIZE + z * step, y = heightAt(wx, wz, seed);
    positions.set([x * step, y, z * step], i * 3);
    const nx = heightAt(wx - 0.5, wz, seed) - heightAt(wx + 0.5, wz, seed), nz = heightAt(wx, wz - 0.5, seed) - heightAt(wx, wz + 0.5, seed);
    const l = Math.hypot(nx, 1, nz);
    normals.set([nx / l, 1 / l, nz / l], i * 3);
    const grass = Math.min(1, Math.max(0, (1 / l - 0.72) * 6)), dry = noise(wx / 17, wz / 17, seed + 9);
    colors.set([0.33 + 0.12 * (1 - grass) + 0.1 * dry * grass, 0.3 + 0.16 * grass, 0.25 - 0.1 * grass, 1], i * 4);
  }
  const indices = new Uint32Array(CELLS * CELLS * 6);
  for (let i = 0, z = 0; z < CELLS; z++) for (let x = 0; x < CELLS; x++, i += 6) {
    const a = z * side + x, b = a + 1, c = a + side, d = c + 1;
    indices.set([a, c, b, b, c, d], i);
  }
  const places: number[] = [];
  for (let k = 0; k < 40; k++) {
    const wx = (cx + dot(cx * 41 + k, cz, seed + 20)) * SIZE, wz = (cz + dot(cx, cz * 43 + k, seed + 21)) * SIZE;
    if (noise(wx / 40, wz / 40, seed + 30) > 0.5) places.push(wx, heightAt(wx, wz, seed) - 0.2, wz, 0.7 + 0.8 * dot(k, cx + cz, seed + 22));
  }
  const trees = new Float32Array(places);
  return transfer({ positions, normals, colors, indices, trees }, [positions, normals, colors, indices, trees]);
});
