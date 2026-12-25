import { gen } from "@haniya/engine";
const rgb = (hex) => [0, 2, 4].map((i) => parseInt(hex.slice(i, i + 2), 16));
function paint(width, height, color) {
  const pixels = new Uint8Array(width * height * 4);
  for (let y = 0; y < height; y++) for (let x = 0; x < width; x++) {
    const c = color(x, y);
    if (c) pixels.set([c[0], c[1], c[2], c[3] ?? 255].map((v) => Math.max(0, Math.min(255, Math.round(v)))), (y * width + x) * 4);
  }
  return gen.image({ width, height, pixels });
}
const palette = {
  K: rgb("191425"),
  H: rgb("2f8086"),
  h: rgb("62c2b6"),
  S: rgb("f2caa2"),
  s: rgb("cf9474"),
  E: rgb("2a1c2e"),
  L: rgb("ffcf5a"),
  l: rgb("fff6cf"),
  C: rgb("2a4f78"),
  c: rgb("3f74a0"),
  B: rgb("6b4232"),
  P: rgb("3a2358"),
  p: rgb("5d3d8a"),
  Y: rgb("ff5d73"),
  W: rgb("ffffff"),
  G: rgb("6e6480"),
  g: rgb("a39bb5"),
  R: rgb("a43a4e"),
  r: rgb("d96a62"),
  M: rgb("7a4b2c"),
  m: rgb("a86f3e"),
  n: rgb("c98e52"),
  T: rgb("4ad6e8"),
  t: rgb("b8f6ff")
};
function drawn(frames) {
  const rows = frames.map((f) => f.split("\n").map((l) => l.trim()).filter(Boolean)), height = rows[0].length, width = rows[0][0].length;
  for (const [i, f] of rows.entries()) if (f.length !== height || f.some((l) => l.length !== width)) throw new Error(`frame ${i} is not ${width} x ${height}: ${f.map((l) => l.length)}`);
  return paint(width * frames.length, height, (x, y) => {
    const letter = rows[Math.floor(x / width)][y][x % width];
    if (letter === ".") return null;
    const c = palette[letter];
    if (!c) throw new Error(`no colour ${letter}`);
    return c;
  });
}
function noise(x, y, seed = 0) {
  let h = Math.imul(x | 0, 374761393) + Math.imul(y | 0, 668265263) + Math.imul(seed | 0, 1442695041);
  h = Math.imul(h ^ h >>> 13, 1274126177);
  return ((h ^ h >>> 16) >>> 0) / 4294967296;
}
function lumps(x, y, size, period, seed = 0) {
  const u = x / size, v = y / size, i = Math.floor(u), j = Math.floor(v), f = u - i, g = v - j;
  const ease = (t) => t * t * (3 - 2 * t), at = (a, b) => noise((a % period + period) % period, (b % period + period) % period, seed);
  const top = at(i, j) + (at(i + 1, j) - at(i, j)) * ease(f), bottom = at(i, j + 1) + (at(i + 1, j + 1) - at(i, j + 1)) * ease(f);
  return top + (bottom - top) * ease(g);
}
const mix = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t];
const lit = (c, by) => [c[0] * by, c[1] * by, c[2] * by, c[3]];
export {
  drawn,
  lit,
  lumps,
  mix,
  noise,
  paint,
  rgb
};
