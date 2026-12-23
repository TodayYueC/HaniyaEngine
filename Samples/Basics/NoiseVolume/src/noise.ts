// Noise in three dimensions whose edges meet, so that a repeated texture has no seams.
function hash(x: number, y: number, z: number, seed: number): number {
  let h = Math.imul(x, 374761393) ^ Math.imul(y, 668265263) ^ Math.imul(z, 1440662683) ^ Math.imul(seed, 974634777);
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  return ((h ^ (h >>> 16)) >>> 0) / 4294967296;
}

/** 0 to 1. `cells` squares along each side of the unit cube, after which it repeats. */
export function noise(x: number, y: number, z: number, cells: number, seed: number): number {
  const px = x * cells, py = y * cells, pz = z * cells, ix = Math.floor(px), iy = Math.floor(py), iz = Math.floor(pz);
  const smooth = (t: number) => t * t * (3 - 2 * t), mix = (a: number, b: number, t: number) => a + (b - a) * t;
  const u = smooth(px - ix), v = smooth(py - iy), w = smooth(pz - iz);
  const at = (dx: number, dy: number, dz: number) => hash((ix + dx) % cells, (iy + dy) % cells, (iz + dz) % cells, seed);
  const line = (dy: number, dz: number) => mix(at(0, dy, dz), at(1, dy, dz), u);
  return mix(mix(line(0, 0), line(1, 0), v), mix(line(0, 1), line(1, 1), v), w);
}

export function cloud(x: number, y: number, z: number): number {
  let sum = 0;
  for (let octave = 0, cells = 4, tall = 0.5; octave < 4; octave++, cells *= 2, tall /= 2) sum += noise(x, y, z, cells, 11 + octave) * tall;
  return sum / 0.9375;
}
