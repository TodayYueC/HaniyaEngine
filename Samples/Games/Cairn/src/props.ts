// Trees, stones, ruins and everything else that stands about.
import { defineAsset, gen, geometry, SeededRng, type ContentNode, type Mesh } from "@haniya/engine";
import { ball, between, boulder, box, dent, facets, hash, join, limb, mix, paint, put, rgb, stone, type Rgb } from "./shapes";

const asset = (name: string, make: () => Mesh): ContentNode => defineAsset(name, () => gen.mesh(make()));
const BARK = rgb("#5b4637"), PALE = rgb("#b9b1a2"), STONE = rgb("#85837f"), DARK = rgb("#55565c"), WOOD = rgb("#6b4c35"), IRON = rgb("#34363d"), GOLD = rgb("#c99a4c");
/** v says how much wind takes hold of a corner. */
const windy = (mesh: Mesh, from: number, to: number): Mesh => { const n = mesh.positions.length / 3, uvs = new Float32Array(n * 2); for (let i = 0; i < n; i++) uvs[i * 2 + 1] = Math.min(1.4, Math.max(0, (mesh.positions[i * 3 + 1]! - from) / (to - from))); return { ...mesh, uvs }; };

function tree(seed: number, tall: number, leaves: readonly Rgb[], bark: Rgb): Mesh {
  const rng = new SeededRng(BigInt(seed)), parts: Mesh[] = [], lean = (rng.next() - 0.5) * 0.5, top: [number, number, number] = [lean, tall * 0.62, (rng.next() - 0.5) * 0.4];
  parts.push(paint(facets(dent(between(limb(0.24 * tall / 6, 0.12 * tall / 6, 7), [0, -0.3, 0], top), 0.02, seed)), bark));
  const crowns = 9;
  for (let i = 0; i < crowns; i++) {
    const a = (i / crowns) * 2.4 * Math.PI * 2, up = i / crowns, out = tall * (0.27 - 0.17 * up) * (0.75 + rng.next() * 0.5), at: [number, number, number] = [lean + Math.cos(a) * out, tall * (0.52 + 0.44 * up), Math.sin(a) * out], size = tall * (0.21 - 0.06 * up) * (0.8 + rng.next() * 0.45);
    if (i < 6) parts.push(paint(between(limb(0.07 * tall / 6, 0.03, 5), [lean * 0.7, tall * (0.34 + 0.24 * up), 0], at), bark));
    const shade = leaves[Math.floor(rng.next() * leaves.length)]!, clump = facets(dent(put(ball(size, 8), at, undefined, [1.15, 0.72, 1.1]), size * 0.2, seed + i));
    parts.push(paint(clump, (p, n) => mix(mix(shade, [0, 0, 0], 0.5), shade, 0.55 + 0.5 * n[1] + (p[1] - at[1]) / size * 0.2)));
  }
  return windy(join(...parts), tall * 0.3, tall);
}
function pine(seed: number, tall: number, green: Rgb): Mesh {
  const parts: Mesh[] = [paint(between(limb(0.16, 0.05, 6), [0, -0.3, 0], [0, tall, 0]), BARK)];
  for (let i = 0; i < 6; i++) { const t = i / 6, r = tall * 0.27 * (1 - t * 0.82), y = tall * (0.2 + 0.76 * t); parts.push(paint(facets(dent(put(geometry.cylinder({ radiusBottom: r, radiusTop: r * 0.12, height: tall * 0.26, segments: 9, caps: true }), [hash(seed, i) * 0.12, y, 0], [0, i * 1.1, 0]), r * 0.12, seed + i)), (_, n) => mix(mix(green, [0, 0, 0], 0.5), green, 0.6 + n[1]))); }
  return windy(join(...parts), tall * 0.4, tall * 1.6);
}
/** Blades of grass around a place, bent by the wind. */
export function meadow(places: readonly (readonly [number, number, number])[], seed: number, colors: readonly Rgb[], tall = 0.42): Mesh {
  const n = places.length, positions = new Float32Array(n * 9), uvs = new Float32Array(n * 6), tint = new Float32Array(n * 12), indices = new Uint32Array(n * 3), rng = new SeededRng(BigInt(seed));
  places.forEach(([x, y, z], i) => {
    const a = rng.next() * Math.PI, high = tall * (0.55 + rng.next() * 0.9), w = 0.035 + rng.next() * 0.03, c = mix(colors[Math.floor(rng.next() * colors.length)]!, colors[0]!, rng.next() * 0.5), lean = (rng.next() - 0.5) * 0.25;
    positions.set([x - Math.cos(a) * w, y - 0.03, z - Math.sin(a) * w, x + Math.cos(a) * w, y - 0.03, z + Math.sin(a) * w, x + lean, y + high, z + lean * 0.6], i * 9);
    uvs.set([0, 0, 1, 0, 0.5, high / 0.42], i * 6); const low = mix(c, [0, 0, 0], 0.42); tint.set([...low, 1, ...low, 1, ...c, 1], i * 12); indices.set([i * 3, i * 3 + 1, i * 3 + 2], i * 3);
  });
  return { ...geometry.normals({ positions, indices, uvs }), colors: tint };
}

const grey = (seed: number, c: Rgb = STONE) => (p: readonly number[]): Rgb => mix(mix(c, DARK, 0.5), c, 0.35 + 0.65 * hash(Math.floor(p[0]! * 1.3), Math.floor(p[1]! * 1.9), seed));
/** Blocks on blocks. */
function wall(length: number, height: number, thick: number, seed: number, broken = 0): Mesh {
  const parts: Mesh[] = [], rows = Math.round(height / 0.55);
  for (let r = 0; r < rows; r++) {
    const top = length * (1 - broken * Math.max(0, r / rows - 0.25)), blocks = Math.max(1, Math.round(top / 1.05)), w = top / blocks;
    for (let i = 0; i < blocks; i++) if (r < rows - 1 || hash(i, r, seed) > broken * 0.8) parts.push(paint(put(stone(w * 0.985, height / rows * 0.97, thick * (0.92 + hash(i, r, seed + 1) * 0.12), seed + i * 7 + r * 31, 0.045, 2), [-length / 2 + w * (i + 0.5) + (r % 2 ? w * 0.12 : -w * 0.12), (r + 0.5) * height / rows, 0]), mix(STONE, DARK, hash(i, r, seed + 2) * 0.7)));
  }
  return join(...parts);
}
const column = (height: number, seed: number, broken = false): Mesh => join(
  paint(put(stone(1.15, 0.35, 1.15, seed), [0, 0.17, 0]), STONE), paint(facets(dent(put(geometry.cylinder({ radiusBottom: 0.42, radiusTop: 0.36, height: height - 0.6, segments: 9 }), [0, height / 2, 0]), 0.03, seed)), grey(seed)),
  ...(broken ? [] : [paint(put(stone(1.05, 0.32, 1.05, seed + 1), [0, height - 0.16, 0]), STONE)]));
const RUNE: readonly (readonly [number, number, number, number])[] = [[0, 0.7, 0, -0.7], [0, 0.45, 0.32, 0.15], [0, 0.1, -0.32, -0.2], [0, -0.35, 0.26, -0.62]];
/** Light in the cuts of a stone; the game says how much with a tint. */
const rune = (size: number): Mesh => paint(join(...RUNE.map(([x, y, u, v]) => put(between(limb(0.035, 0.035, 4), [x * size, y * size, 0], [u * size, v * size, 0]), [0, 0, 0], undefined, [1, 1, 0.5]))), rgb("#ffc56e"), 1);
const planks = (width: number, length: number, seed: number): Mesh => join(...Array.from({ length: Math.round(length / 0.36) }, (_, i) => paint(put(facets(dent(box(width * (0.96 + hash(i, seed) * 0.08), 0.12, 0.33), 0.012, i)), [(hash(i, seed, 1) - 0.5) * 0.1, 0, -length / 2 + 0.18 + i * 0.36]), mix(WOOD, BARK, hash(i, seed, 2)))),
  ...[1, -1].flatMap((s) => [paint(put(box(0.16, 0.16, length), [s * width * 0.4, -0.13, 0]), BARK), paint(put(box(0.08, 0.08, length), [s * width * 0.5, 0.85, 0]), WOOD), ...Array.from({ length: 6 }, (_, i) => paint(put(box(0.1, 0.95, 0.1), [s * width * 0.5, 0.4, -length / 2 + 0.3 + i * (length - 0.6) / 5]), BARK))]));

const AUTUMN = [rgb("#c8622b"), rgb("#d88a2e"), rgb("#b1402a"), rgb("#d9a83f")], GOLDEN = [rgb("#d6a23a"), rgb("#e0bd55"), rgb("#c07f2c")];
export const props = {
  tree0: asset("tree0", () => tree(11, 7.5, AUTUMN, BARK)), tree1: asset("tree1", () => tree(23, 6, GOLDEN, PALE)), tree2: asset("tree2", () => tree(37, 9, AUTUMN, BARK)),
  bush: asset("bush", () => windy(join(...[0, 1, 2, 3].map((i) => paint(facets(dent(put(ball(0.55, 8), [Math.cos(i * 1.9) * 0.45, 0.3 + (i % 2) * 0.18, Math.sin(i * 1.9) * 0.4], undefined, [1.1, 0.75, 1]), 0.11, i)), (_, n) => mix(rgb("#4f4a22"), GOLDEN[i % 3]!, 0.5 + n[1] * 0.6)))), 0, 1.6)),
  pine0: asset("pine0", () => pine(5, 7.5, rgb("#2f4f4a"))), pine1: asset("pine1", () => pine(9, 5.2, rgb("#365a50"))),
  rock0: asset("rock0", () => paint(boulder(1, 3), grey(1))), rock1: asset("rock1", () => paint(boulder(1, 8), grey(2))), rock2: asset("rock2", () => paint(join(boulder(1, 14), put(boulder(0.6, 15), [0.9, -0.1, 0.4])), grey(3))),
  cliff: asset("cliff", () => paint(join(...[0, 1, 2, 3].map((i) => put(stone(3.2, 7 + hash(i, 5) * 3, 3, 50 + i, 0.12), [(i - 1.5) * 2.5, 2.4, hash(i, 6) * 1.4], [hash(i) * 0.16 - 0.08, hash(i, 2) * 0.7, hash(i, 3) * 0.2 - 0.1]))), grey(4))),
  wall: asset("wall", () => wall(6, 3.4, 0.8, 1)), broken: asset("broken", () => wall(6, 3.2, 0.8, 7, 0.75)), pier: asset("pier", () => wall(1.9, 3.4, 0.8, 17)), low: asset("low", () => wall(4, 1.1, 0.7, 13, 0.4)),
  column: asset("column", () => column(4.6, 3)), stump: asset("stump", () => column(2.1, 9, true)), beam: asset("beam", () => paint(stone(6.6, 0.6, 0.9, 21), STONE)),
  standing: asset("standing", () => paint(put(facets(dent(put(stone(1.5, 3.8, 0.9, 31, 0.08), [0, 0, 0], undefined, [1, 1, 1]), 0.05, 2)), [0, 1.7, 0], [0.03, 0, 0.04]), grey(6, rgb("#8f8b80")))), rune: asset("rune", () => rune(1)),
  hearth: asset("hearth", () => join(...Array.from({ length: 9 }, (_, i) => paint(put(boulder(0.24, i + 60), [Math.cos(i * 0.698) * 0.75, 0.08, Math.sin(i * 0.698) * 0.75]), STONE)), ...[0, 1, 2, 3].map((i) => paint(between(limb(0.07, 0.055, 6), [Math.cos(i * 1.57 + 0.4) * 0.5, 0.06, Math.sin(i * 1.57 + 0.4) * 0.5], [Math.cos(i * 1.57 + 3.3) * 0.1, 0.42, Math.sin(i * 1.57 + 3.3) * 0.1]), rgb("#2c211c"))),
    paint(put(stone(0.5, 1.5, 0.34, 71), [0, 0.7, -1.15], [-0.08, 0, 0]), STONE))),
  coals: asset("coals", () => paint(put(facets(dent(ball(0.34, 8), 0.06, 4)), [0, 0.06, 0], undefined, [1.1, 0.45, 1.1]), rgb("#ff7a22"), 1)),
  winch: asset("winch", () => join(...[1, -1].flatMap((s) => [paint(between(box(0.18, 1, 0.18), [s * 0.7, -0.2, 0.35], [s * 0.7, 1.9, 0]), WOOD), paint(between(box(0.18, 1, 0.18), [s * 0.7, -0.2, -0.35], [s * 0.7, 1.9, 0]), WOOD)]), paint(put(limb(0.26, 0.26, 10), [0, 1.2, 0], [0, 0, Math.PI / 2], [1, 1.5, 1]), BARK), paint(put(limb(0.34, 0.34, 10), [0, 1.2, 0], [0, 0, Math.PI / 2], [1, 0.7, 1]), rgb("#b49a6a")))),
  bridge: asset("bridge", () => planks(3.4, 14, 3)),
  gate: asset("gate", () => join(...[-1.2, -0.4, 0.4, 1.2].map((x, i) => paint(put(facets(dent(box(0.78, 3.6, 0.22), 0.015, i)), [x, 1.8, 0]), mix(WOOD, BARK, hash(i)))), ...[0.7, 2.9].map((y) => paint(put(box(3.3, 0.2, 0.3), [0, y, 0]), IRON)), paint(put(geometry.torus({ radius: 0.24, tube: 0.05, segments: 12, tubeSegments: 6 }), [0.4, 1.7, 0.2], [Math.PI / 2, 0, 0]), GOLD))),
  bars: asset("bars", () => paint(join(...[-1.2, -0.72, -0.24, 0.24, 0.72, 1.2].map((x) => put(limb(0.06, 0.06, 6), [x, 1.75, 0], undefined, [1, 3.5, 1])), ...[0.5, 1.8, 3.1].map((y) => put(box(2.9, 0.12, 0.12), [0, y, 0]))), IRON)),
  torch: asset("torch", () => join(paint(between(limb(0.03, 0.06, 6), [0, -0.5, 0.05], [0, 0.1, 0.2]), WOOD), paint(put(limb(0.1, 0.13, 7), [0, 0.12, 0.21], undefined, [1, 0.16, 1]), IRON), paint(put(facets(dent(ball(0.1, 6), 0.02, 3)), [0, 0.24, 0.21], undefined, [1, 1.5, 1]), rgb("#ff9a3a"), 1))),
  arch: asset("arch", () => join(paint(put(stone(1.2, 4.4, 1.6, 81), [-2.4, 2.2, 0]), grey(7)), paint(put(stone(1.2, 4.4, 1.6, 82), [2.4, 2.2, 0]), grey(8)), paint(put(stone(6.4, 1.1, 1.7, 83), [0, 4.9, 0]), grey(9)))),
  blade: asset("blade", () => join(paint(put(limb(0.05, 0.05, 6), [0, -1.8, 0], undefined, [1, 3.6, 1]), IRON), paint(facets(put(geometry.cylinder({ radiusBottom: 0.75, radiusTop: 0.75, height: 0.07, segments: 16 }), [0, -3.7, 0], [Math.PI / 2, 0, 0], [1.25, 1, 0.8])), rgb("#a9b3bb")))),
  chest: asset("chest", () => join(paint(put(box(1.1, 0.55, 0.7), [0, 0.28, 0]), WOOD), paint(put(box(1.16, 0.09, 0.76), [0, 0.12, 0]), IRON), paint(put(box(0.18, 0.24, 0.06), [0, 0.5, 0.37]), GOLD))), lid: asset("lid", () => join(paint(put(geometry.cylinder({ radiusBottom: 0.36, radiusTop: 0.36, height: 1.1, segments: 12 }), [0, 0, 0.35], [0, 0, Math.PI / 2], [0.6, 1, 1]), WOOD), paint(put(box(1.16, 0.08, 0.1), [0, 0.1, 0.62]), IRON))),
  crate: asset("crate", () => join(paint(facets(dent(box(0.9, 0.9, 0.9), 0.015, 2)), WOOD), ...[-1, 1].flatMap((s) => [paint(put(box(0.96, 0.12, 0.96), [0, s * 0.4, 0]), BARK), paint(put(box(0.12, 0.9, 0.96), [s * 0.42, 0, 0]), BARK)]))),
  splinter: asset("splinter", () => paint(facets(dent(box(0.5, 0.12, 0.2), 0.02, 5)), WOOD)), ice: asset("ice", () => paint(facets(dent(ball(0.2, 6), 0.05, 7)), rgb("#9fe6ff"), 0.6)),
  banner: asset("banner", () => { const n = 8, positions: number[] = [], uvs: number[] = [], indices: number[] = []; for (let j = 0; j <= n; j++) for (const x of [-0.45, 0, 0.45]) { positions.push(x, -j * 0.3 - (x === 0 && j === n ? 0.25 : 0), 0); uvs.push(0, j / n); } for (let j = 0; j < n; j++) for (let i = 0; i < 2; i++) { const o = j * 3 + i; indices.push(o, o + 3, o + 1, o + 1, o + 3, o + 4); } return paint(geometry.normals({ positions: Float32Array.from(positions), uvs: Float32Array.from(uvs), indices: Uint32Array.from(indices) }), (p) => (Math.abs(p[1] + 1.1) < 0.2 ? GOLD : rgb("#7d2b27"))); }),
  bit: asset("bit", () => paint(facets(dent(ball(0.12, 6), 0.03, 9)), rgb("#8c8a86"))),
  ring: asset("ring", () => paint(geometry.torus({ radius: 1, tube: 0.09, segments: 48, tubeSegments: 5 }), rgb("#bfe9ff"), 1)), disc: asset("disc", () => paint(put(geometry.cylinder({ radiusBottom: 1, radiusTop: 1, height: 0.04, segments: 32 }), [0, 0, 0]), rgb("#8fdcff"), 1)),
  spear: asset("spear", () => paint(facets(dent(join(put(geometry.cylinder({ radiusBottom: 0.16, radiusTop: 0, height: 0.6, segments: 5 }), [0, 0.3, 0]), put(geometry.cylinder({ radiusBottom: 0, radiusTop: 0.16, height: 1.3, segments: 5 }), [0, -0.65, 0])), 0.02, 3)), rgb("#a9e8ff"), 0.7)),
  brazier: asset("brazier", () => join(paint(put(stone(1.6, 0.9, 1.6, 91), [0, 0.45, 0]), DARK), paint(put(facets(geometry.cylinder({ radiusBottom: 0.6, radiusTop: 1.3, height: 0.9, segments: 10 })), [0, 1.3, 0]), IRON))),
};
export type Prop = keyof typeof props;
/** What a heap of stones is made of: how large, and how it stands. */
export const HARD: Partial<Record<Prop, "hull" | "mesh">> = { tree0: "mesh", rock0: "hull", rock1: "hull", rock2: "hull", cliff: "mesh", wall: "mesh", broken: "mesh", low: "mesh", column: "hull", stump: "hull", beam: "hull", standing: "hull", hearth: "mesh", winch: "hull", arch: "mesh", crate: "hull", chest: "hull", brazier: "hull" };
