// Pictures of pixels: from letters, or from a function that says the colour of each. Run when the game is built.
import { gen, type ContentNode } from "@haniya/engine";

export type Rgb = readonly [number, number, number, number?];
export const rgb = (hex: string): Rgb => [0, 2, 4].map((i) => parseInt(hex.slice(i, i + 2), 16)) as unknown as Rgb;

export function paint(width: number, height: number, color: (x: number, y: number) => Rgb | null): ContentNode {
  const pixels = new Uint8Array(width * height * 4);
  for (let y = 0; y < height; y++) for (let x = 0; x < width; x++) {
    const c = color(x, y);
    if (c) pixels.set([c[0], c[1], c[2], c[3] ?? 255].map((v) => Math.max(0, Math.min(255, Math.round(v)))), (y * width + x) * 4);
  }
  return gen.image({ width, height, pixels });
}

const palette: Record<string, Rgb> = {
  K: rgb("191425"), H: rgb("2f8086"), h: rgb("62c2b6"), S: rgb("f2caa2"), s: rgb("cf9474"), E: rgb("2a1c2e"), L: rgb("ffcf5a"), l: rgb("fff6cf"),
  C: rgb("2a4f78"), c: rgb("3f74a0"), B: rgb("6b4232"), P: rgb("3a2358"), p: rgb("5d3d8a"), Y: rgb("ff5d73"), W: rgb("ffffff"), G: rgb("6e6480"), g: rgb("a39bb5"),
  R: rgb("a43a4e"), r: rgb("d96a62"), M: rgb("7a4b2c"), m: rgb("a86f3e"), n: rgb("c98e52"), T: rgb("4ad6e8"), t: rgb("b8f6ff"),
};

/** Frames of the same size side by side, each written as lines of letters. */
export function drawn(frames: readonly string[]): ContentNode {
  const rows = frames.map((f) => f.split("\n").map((l) => l.trim()).filter(Boolean)), height = rows[0]!.length, width = rows[0]![0]!.length;
  for (const [i, f] of rows.entries()) if (f.length !== height || f.some((l) => l.length !== width)) throw new Error(`frame ${i} is not ${width} x ${height}: ${f.map((l) => l.length)}`);
  return paint(width * frames.length, height, (x, y) => {
    const letter = rows[Math.floor(x / width)]![y]![x % width]!;
    if (letter === ".") return null;
    const c = palette[letter];
    if (!c) throw new Error(`no colour ${letter}`);
    return c;
  });
}

/** 0 to 1, always the same for the same numbers. */
export function noise(x: number, y: number, seed = 0): number {
  let h = Math.imul(x | 0, 374761393) + Math.imul(y | 0, 668265263) + Math.imul(seed | 0, 1442695041);
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  return ((h ^ (h >>> 16)) >>> 0) / 4294967296;
}
/** Noise with soft lumps of a size, that repeats after `period` lumps. */
export function lumps(x: number, y: number, size: number, period: number, seed = 0): number {
  const u = x / size, v = y / size, i = Math.floor(u), j = Math.floor(v), f = u - i, g = v - j;
  const ease = (t: number) => t * t * (3 - 2 * t), at = (a: number, b: number) => noise(((a % period) + period) % period, ((b % period) + period) % period, seed);
  const top = at(i, j) + (at(i + 1, j) - at(i, j)) * ease(f), bottom = at(i, j + 1) + (at(i + 1, j + 1) - at(i, j + 1)) * ease(f);
  return top + (bottom - top) * ease(g);
}
export const mix = (a: Rgb, b: Rgb, t: number): Rgb => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t];
export const lit = (c: Rgb, by: number): Rgb => [c[0] * by, c[1] * by, c[2] * by, c[3]];
