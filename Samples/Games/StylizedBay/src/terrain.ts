import { DataTexture, Scalar, geometry, type Mesh, type Vec3 } from "@haniya/engine";
import { linear, paint } from "./color";

/** The part of the world that has ground, in metres; the sea goes on around it. */
export const AREA = 288;
const CELLS = 160;

export const LIGHTHOUSE: Vec3 = [54, 4.4, -9];
/** Where lanterns are handed over: the end of the lighthouse pier. */
export const DOCK: Vec3 = [27, 0, -4];
/** Rocks in the water: x, z, radius. */
export const ROCKS: readonly (readonly [number, number, number])[] = [
  [-20, 18, 2.6], [-15.5, 20.5, 1.7], [4, 21, 2.2], [20, 12, 1.9], [23, 15, 1.4], [-36, -6, 2.0], [-42, 22, 2.9], [8, 42, 3.1], [13, 39, 1.8],
  [36, 34, 2.7], [-6, -12, 1.5], [46, 14, 2.2], [-58, 14, 2.4],
];

const hash = (x: number, z: number) => {
  let h = Math.imul(x | 0, 374761393) ^ Math.imul(z | 0, 668265263);
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  return ((h ^ (h >>> 16)) >>> 0) / 4294967296;
};
/** Smooth noise, 0..1. */
export function noise(x: number, z: number): number {
  const ix = Math.floor(x), iz = Math.floor(z), fx = x - ix, fz = z - iz;
  const u = fx * fx * (3 - 2 * fx), v = fz * fz * (3 - 2 * fz);
  const low = hash(ix, iz) * (1 - u) + hash(ix + 1, iz) * u, high = hash(ix, iz + 1) * (1 - u) + hash(ix + 1, iz + 1) * u;
  return low * (1 - v) + high * v;
}

/** Metres inland from the shore line, negative at sea. */
function inland(x: number, z: number): number {
  const rough = noise(x * 0.06 + 9, z * 0.06) * 9 + noise(x * 0.17, z * 0.17 + 4) * 3 - 6;
  const north = -z - 33 + 8 * Math.sin(x * 0.045 + 0.6);
  const east = 18 - Math.hypot((x - LIGHTHOUSE[0]) * 0.9, z - LIGHTHOUSE[2]);
  const west = 21 - Math.hypot((x + 78) * 0.8, z + 14);
  const isle = Math.max(6 - Math.hypot(x + 30, z - 48), 8 - Math.hypot(x - 44, z - 58));
  return Math.max(north, east, west, isle) + rough;
}

/** Height of the ground above the calm sea. */
export function height(x: number, z: number): number {
  const d = inland(x, z);
  if (d < 0) return Math.max(-9, d * 0.34 - 0.15);
  const hill = Math.max(d - 4, 0);
  let h = -0.15 + Math.min(d, 4) * 0.33 + hill * 0.24 + Scalar.smoothstep(26, 95, d) * (14 + 26 * noise(x * 0.025, z * 0.025));
  h += Scalar.smoothstep(3, 14, d) * (noise(x * 0.09, z * 0.09) - 0.35) * 2.6;
  // Terraces make room for houses and draw calm lines along the hill.
  const step = Math.round(h / 2) * 2;
  h = Scalar.lerp(h, step, 0.7 * Scalar.smoothstep(1.2, 2.2, h) * (1 - Scalar.smoothstep(11, 16, h)));
  const plot = Math.hypot(x - LIGHTHOUSE[0], z - LIGHTHOUSE[2]);
  return Scalar.lerp(LIGHTHOUSE[1], h, Scalar.smoothstep(5, 10, plot));
}

export const slope = (x: number, z: number) => Math.hypot(height(x + 0.6, z) - height(x - 0.6, z), height(x, z + 0.6) - height(x, z - 0.6)) / 1.2;

const samples = (() => {
  const n = CELLS + 1, out = new Float32Array(n * n);
  for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) out[j * n + i] = height((i / CELLS - 0.5) * AREA, (j / CELLS - 0.5) * AREA);
  return out;
})();

export function groundMesh(): Mesh {
  const n = CELLS + 1, size = AREA / CELLS, positions = new Float32Array(n * n * 3), colors = new Float32Array(n * n * 4);
  const indices = new Uint32Array(CELLS * CELLS * 6);
  const sand = linear("#ecd3a0"), wet = linear("#b99e72"), grass = linear("#8dbb57"), meadow = linear("#6da350"), rock = linear(paint.rock), high = linear("#7f8f86");
  const mix = (a: Vec3, b: Vec3, t: number): Vec3 => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t];
  for (let j = 0, at = 0; j < n; j++) for (let i = 0; i < n; i++, at++) {
    const h = samples[at], x = (i / CELLS - 0.5) * AREA, z = (j / CELLS - 0.5) * AREA;
    positions.set([x, h, z], at * 3);
    const left = samples[at - (i > 0 ? 1 : 0)], right = samples[at + (i < CELLS ? 1 : 0)], up = samples[at - (j > 0 ? n : 0)], down = samples[at + (j < CELLS ? n : 0)];
    const steep = Math.hypot(right - left, down - up) / (2 * size), patch = noise(x * 0.12, z * 0.12);
    let c = mix(wet, sand, Scalar.smoothstep(0.1, 0.45, h));
    c = mix(c, mix(grass, meadow, Scalar.smoothstep(0.35, 0.6, patch)), Scalar.smoothstep(0.9, 1.15, h + (patch - 0.5) * 0.5));
    c = mix(c, rock, Scalar.smoothstep(0.62, 0.8, steep + (patch - 0.5) * 0.15));
    c = mix(c, high, Scalar.smoothstep(16, 26, h));
    colors.set([...c, 1], at * 4);
  }
  for (let j = 0, at = 0; j < CELLS; j++) for (let i = 0; i < CELLS; i++, at += 6) {
    const a = j * n + i;
    indices.set([a, a + n, a + 1, a + 1, a + n, a + n + 1], at);
  }
  return geometry.normals({ positions, colors, indices });
}

/** The same heights for the water shader. */
export function groundTexture(): DataTexture {
  const n = CELLS + 1, texture = new DataTexture({ width: n, height: n, format: "r16f" });
  return texture.fill((x, y) => samples[y * n + x]);
}
/** Which part of the world the texture covers, corner and size, so that its pixel centres are the samples. */
export const GROUND_AREA: [number, number, number, number] = (() => {
  const pixel = AREA / CELLS;
  return [-AREA / 2 - pixel / 2, -AREA / 2 - pixel / 2, AREA + pixel, AREA + pixel];
})();

/** A flat sheet, fine near the middle and coarse towards the horizon. */
export function seaMesh(): Mesh {
  const cells = 220, n = cells + 1, positions = new Float32Array(n * n * 3), indices = new Uint32Array(cells * cells * 6);
  const reach = (i: number) => { const t = (i / cells) * 2 - 1; return t * 78 + Math.sign(t) * Math.abs(t) ** 7 * 1500; };
  for (let j = 0, at = 0; j < n; j++) for (let i = 0; i < n; i++, at += 3) positions.set([reach(i), 0, reach(j)], at);
  for (let j = 0, at = 0; j < cells; j++) for (let i = 0; i < cells; i++, at += 6) {
    const a = j * n + i;
    indices.set([a, a + n, a + 1, a + 1, a + n, a + n + 1], at);
  }
  return geometry.normals({ positions, indices });
}
