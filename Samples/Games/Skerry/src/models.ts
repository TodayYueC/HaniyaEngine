// Everything one sees, made of a few shapes each.
import { defineAsset, gen, geometry, type ContentNode, type Mesh } from "@haniya/engine";
import { height, inland } from "./isle";
import { ball, between, boulder, box, facets, hash, join, limb, mix, noise, paint, put, rgb, stone, turned, type Rgb } from "./shapes";

const C = { rock: rgb("#6f7f80"), pale: rgb("#b9b8a4"), moss: rgb("#6f8158"), wet: rgb("#33505a"), white: rgb("#efe6d0"), red: rgb("#c8432e"), dark: rgb("#24343c"), wood: rgb("#9a6b42"), plank: rgb("#7d5a3e"), brass: rgb("#d9a441"), lamp: rgb("#ffc873"),
  yellow: rgb("#f2b632"), coral: rgb("#e0583a"), skin: rgb("#d9a07a"), boots: rgb("#2c2f36"), crab: rgb("#c9482f"), claw: rgb("#e8793f"), shell: rgb("#5d6b66"), barnacle: rgb("#c9c7ae"), shade: rgb("#a9d6cf"), rope: rgb("#c9b083"), sail: rgb("#efe3c6") };
const model = (key: string, make: () => Mesh): ContentNode => defineAsset(key, () => gen.mesh(make()));
const cone = (below: number, above: number, high: number, n = 12): Mesh => geometry.cylinder({ radiusBottom: below, radiusTop: above, height: high, segments: n });
const cross = (mesh: Mesh): Mesh => put(mesh, [0, 0, 0], [0, 0, Math.PI / 2]);

/** The island as a net, finer than what one stands on is rough. */
function isle(): Mesh {
  const wide = 96, deep = 68, w = 36, h = 25, n = wide + 1, positions = new Float32Array(n * (deep + 1) * 3), indices: number[] = [];
  for (let j = 0, v = 0; j <= deep; j++) for (let i = 0; i <= wide; i++, v++) {
    const x = (i / wide - 0.5) * w, z = (j / deep - 0.5) * h, d = inland(x, z);
    positions.set([x, height(x, z) + (noise(x * 1.3, z * 1.3, 3) - 0.5) * 0.16 * Math.min(1, Math.max(0, d * 9 + 1)) + (d < 0.03 ? (hash(i, j) - 0.5) * 0.24 : 0), z], v * 3);
  }
  for (let j = 0; j < deep; j++) for (let i = 0; i < wide; i++) { const a = j * n + i; if ((i + j) % 2) indices.push(a, a + n, a + 1, a + 1, a + n, a + n + 1); else indices.push(a, a + n + 1, a + 1, a, a + n, a + n + 1); }
  return paint(facets({ positions, indices: Uint32Array.from(indices) }), (at, normal) => {
    const d = inland(at[0], at[2]), patch = noise(at[0] * 0.6, at[2] * 0.6, 9), rock = mix(C.wet, mix(C.rock, C.pale, patch * 0.7), (d + 0.02) * 7);
    return d > 0.3 && patch > 0.42 ? mix(rock, C.moss, Math.min(1, (patch - 0.42) * 9)) : normal[1] < 0.75 ? mix(rock, C.wet, 0.4) : rock;
  });
}
function tower(): Mesh {
  const parts: Mesh[] = [paint(put(cone(2.45, 2.35, 0.7, 16), [0, 0.35, 0]), C.rock)];
  for (let i = 0; i < 5; i++) { const low = 1.95 - i * 0.14; parts.push(paint(put(cone(low, low - 0.14, 1.12, 16), [0, 1.26 + i * 1.12, 0]), i % 2 ? C.red : C.white)); }
  parts.push(paint(put(cone(1.55, 1.75, 0.22, 16), [0, 6.35, 0]), C.dark), paint(put(cone(1.0, 1.0, 0.35, 10), [0, 6.6, 0]), C.dark), paint(put(cone(1.35, 0.1, 0.95, 10), [0, 8.35, 0]), C.red), paint(put(ball(0.17), [0, 8.95, 0]), C.brass));
  for (let i = 0; i < 8; i++) { const a = (i / 8) * Math.PI * 2, x = Math.cos(a), z = Math.sin(a); parts.push(paint(put(cone(0.045, 0.045, 1.1, 5), [x * 0.95, 7.3, z * 0.95]), C.dark), paint(between(limb(0.03, 0.03, 4), [x * 1.6, 6.4, z * 1.6], [x * 1.6, 7, z * 1.6]), C.dark)); }
  parts.push(paint(put(geometry.torus({ radius: 1.6, tube: 0.035, tubeSegments: 5, segments: 24 }), [0, 7, 0]), C.dark));
  // The door to the south, with the hatch for the oil beside it.
  parts.push(paint(put(box(1.15, 1.9, 0.35), [0, 1.35, 1.85]), C.plank), paint(put(box(1.4, 0.2, 0.5), [0, 2.4, 1.85]), C.dark), paint(put(ball(0.09), [0.35, 1.35, 2.07]), C.brass), paint(put(box(1.8, 0.4, 0.9), [0, 0.35, 2.3]), C.pale));
  for (const y of [3.6, 5]) parts.push(paint(put(box(0.42, 0.6, 0.2), [0, y, 1.62 - (y - 3.6) * 0.13]), C.lamp, 0.75));
  return join(...parts);
}
function hut(): Mesh {
  const roof = (side: number) => paint(put(box(3.5, 0.14, 1.75), [0, 2.55, side * 0.72], [side * 0.72, 0, 0]), C.dark);
  return join(paint(put(stone(3, 1.9, 2.3, 4, 0.05), [0, 0.95, 0]), C.pale), paint(put(box(2.9, 0.9, 1.3), [0, 2.2, 0]), C.pale), roof(1), roof(-1), paint(put(stone(0.55, 1.4, 0.55, 8), [-0.95, 3.1, -0.1]), C.rock),
    paint(put(box(0.8, 1.45, 0.14), [0.55, 0.75, 1.2]), C.coral), paint(put(box(0.62, 0.55, 0.12), [-0.65, 1.2, 1.2]), C.lamp, 0.8), paint(put(box(0.06, 0.6, 0.16), [-0.65, 1.2, 1.21]), C.dark), paint(put(box(0.66, 0.06, 0.16), [-0.65, 1.2, 1.21]), C.dark));
}
const post = (): Mesh => join(paint(put(cone(0.1, 0.08, 2.1, 6), [0, 1.05, 0]), C.wood), paint(put(box(0.8, 0.1, 0.12), [0.28, 2.05, 0]), C.wood));
const bell = (): Mesh => join(paint(put(geometry.cylinder({ radiusBottom: 0.27, radiusTop: 0.13, height: 0.4, segments: 10 }), [0, -0.28, 0]), C.brass), paint(put(ball(0.07), [0, -0.52, 0]), C.dark));
const wood = (): Mesh => join(paint(between(limb(0.1, 0.08, 6), [-0.55, 0, 0.05], [0.55, 0.06, 0]), C.wood), paint(between(limb(0.08, 0.06, 6), [-0.45, 0.02, -0.16], [0.5, 0.02, -0.12]), C.plank), paint(between(limb(0.06, 0.04, 5), [0.1, 0.05, 0], [0.3, 0.3, 0.05]), C.wood));
const barrel = (): Mesh => cross(join(paint(turned([[0.001, -0.5], [0.33, -0.5], [0.42, 0], [0.33, 0.5], [0.001, 0.5]], 12), C.plank), ...[-0.3, 0.3].map((y) => paint(put(geometry.torus({ radius: 0.385, tube: 0.035, tubeSegments: 5, segments: 14 }), [0, y, 0]), C.brass))));
const coat = (color: Rgb): Mesh => join(paint(put(turned([[0.36, 0], [0.33, 0.1], [0.24, 0.5], [0.2, 0.72], [0.09, 0.8]], 10), [0, 0.42, 0]), color), paint(put(ball(0.17, 9), [0, 1.33, 0.02]), C.skin),
  paint(put(turned([[0.33, 0], [0.2, 0.06], [0.18, 0.18], [0.001, 0.25]], 10), [0, 1.39, -0.02], [-0.16, 0, 0]), color), paint(put(ball(0.12, 7), [0, 1.22, 0.1], undefined, [1, 0.8, 0.7]), C.white),
  paint(put(box(0.03, 0.5, 0.03), [0, 0.85, 0.275], [-0.18, 0, 0]), C.dark), ...[-1, 1].map((x) => paint(put(ball(0.022, 5), [x * 0.065, 1.36, 0.17]), C.boots)));
const sleeve = (color: Rgb, staff: boolean): Mesh => join(paint(between(limb(0.075, 0.09, 6), [0, -0.42, 0], [0, 0, 0]), color), paint(put(ball(0.075, 6), [0, -0.47, 0]), C.skin),
  ...(staff ? [paint(between(limb(0.03, 0.03, 5), [0, -0.5, -0.55], [0, -0.44, 0.95]), C.wood), paint(put(box(0.17, 0.05, 0.17), [0, -0.42, 0.98]), C.dark), paint(put(ball(0.085, 6), [0, -0.53, 0.98]), C.lamp, 0.95), paint(put(box(0.17, 0.05, 0.17), [0, -0.64, 0.98]), C.dark)] : []));
const leg = (): Mesh => join(paint(between(limb(0.085, 0.09, 6), [0, -0.36, 0], [0, 0, 0]), C.dark), paint(put(box(0.15, 0.13, 0.27), [0, -0.39, 0.05]), C.boots));
/** uv: which leg steps when, and how high. */
const stepping = (mesh: Mesh, when: number, high: number): Mesh => { const n = mesh.positions.length / 3, uvs = new Float32Array(n * 2); for (let i = 0; i < n; i++) uvs.set([when, high * (mesh.positions[i * 3 + 1]! < 0.12 ? 1 : 0)], i * 2); return { ...mesh, uvs }; };
function crab(old: boolean): Mesh {
  const color = old ? C.shell : C.crab, parts = [stepping(paint(put(ball(0.36, 9), [0, 0.32, 0], undefined, [1.25, 0.55, 0.95]), (at) => (old && hash(at[0] * 9, at[1] * 9, at[2] * 9) > 0.6 ? C.barnacle : color), old ? 0.1 : 0.2), 0, 0)];
  for (const x of [-1, 1]) {
    parts.push(stepping(join(paint(between(limb(0.025, 0.02, 4), [x * 0.13, 0.42, 0.28], [x * 0.16, 0.62, 0.36]), color), paint(put(ball(0.055, 6), [x * 0.16, 0.65, 0.37]), old ? C.lamp : C.white, old ? 0.9 : 0)), 0, 0));
    for (let i = 0; i < 3; i++) parts.push(stepping(join(paint(between(limb(0.045, 0.05, 4), [x * 0.35, 0.28, 0.18 - i * 0.2], [x * 0.66, 0.42, 0.22 - i * 0.26]), color, 0.15), paint(between(limb(0.045, 0.015, 4), [x * 0.66, 0.42, 0.22 - i * 0.26], [x * 0.85, 0, 0.26 - i * 0.3]), color, 0.15)), (i / 3 + (x > 0 ? 0.5 : 0)) % 1, 0.16));
  }
  if (old) for (let i = 0; i < 9; i++) parts.push(stepping(paint(put(cone(0.07, 0.03, 0.1, 5), [(hash(i) - 0.5) * 0.6, 0.46 + 0.05 * hash(i, 2), (hash(i, 1) - 0.6) * 0.45], [hash(i, 3) - 0.5, 0, hash(i, 4) - 0.5]), C.barnacle), 0, 0));
  return join(...parts);
}
const claw = (old: boolean): Mesh => stepping(join(paint(between(limb(0.05, 0.06, 5), [0, 0, 0], [0, 0.05, 0.25]), old ? C.shell : C.crab), paint(put(ball(0.15, 7), [0, 0.08, 0.36], undefined, [0.8, 0.7, 1.2]), old ? C.barnacle : C.claw, 0.22),
  paint(put(cone(0.08, 0.01, 0.28, 5), [0.06, 0.08, 0.6], [1.45, 0, 0.15]), old ? C.barnacle : C.claw, 0.22), paint(put(cone(0.06, 0.01, 0.22, 5), [-0.07, 0.08, 0.56], [1.45, 0, -0.35]), old ? C.barnacle : C.claw, 0.22)), 0, 0);
function shade(): Mesh {
  const body = turned([[0.42, 0], [0.34, 0.25], [0.24, 0.7], [0.21, 1.05], [0.23, 1.3], [0.12, 1.52], [0.001, 1.56]], 11);
  for (let i = 0; i < body.positions.length; i += 3) if (body.positions[i + 1]! < 0.1) body.positions[i + 1]! += 0.26 * hash(Math.round(Math.atan2(body.positions[i + 2]!, body.positions[i]!) * 8));
  return join(paint(facets(body), C.shade, 0.5), ...[-1, 1].map((x) => paint(put(ball(0.045, 6), [x * 0.085, 1.27, 0.2]), C.dark)), ...[-1, 1].map((x) => paint(between(limb(0.05, 0.02, 5), [x * 0.2, 1, 0.05], [x * 0.24, 0.85, 0.5]), C.shade, 0.5)));
}
function ship(): Mesh {
  const hull = geometry.box({ width: 4.4, height: 0.9, depth: 1.3 });
  for (let i = 0; i < hull.positions.length; i += 3) if (hull.positions[i + 1]! < 0) { hull.positions[i]! *= 0.72; hull.positions[i + 2]! *= 0.6; }
  const sail = (x: number, w: number, h: number): Mesh => { const m = box(w, h, 0.05); return paint(put(m, [x, 1.1 + h / 2, 0], [0, 0.3, 0]), C.sail); };
  return join(paint(put(geometry.normals(hull), [0, 0.35, 0]), C.plank), paint(put(box(4.5, 0.12, 1.36), [0, 0.8, 0]), C.red), paint(put(box(1, 0.6, 0.8), [-1.4, 1.1, 0]), C.white), paint(put(box(0.3, 0.26, 0.86), [-1.4, 1.15, 0]), C.lamp, 0.9),
    paint(put(cone(0.06, 0.04, 3.4, 5), [0.1, 2.3, 0]), C.wood), paint(put(cone(0.05, 0.04, 2.6, 5), [1.4, 1.9, 0]), C.wood), sail(0.55, 1.3, 2.2), sail(1.75, 0.9, 1.6), paint(put(ball(0.1, 6), [0.1, 4.05, 0]), C.lamp, 1));
}
/** The beam: a flat fan that lies in the air. uv.x goes out, uv.y across. */
function fan(): Mesh {
  const long = 34, n = 12, positions: number[] = [], uvs: number[] = [], indices: number[] = [];
  for (let i = 0; i <= n; i++) for (const v of [0, 1]) { const r = (i / n) * long; positions.push((v - 0.5) * (0.5 + r * 0.24), -r * 0.055, r); uvs.push(i / n, v); }
  for (let i = 0; i < n; i++) { const a = i * 2; indices.push(a, a + 2, a + 1, a + 1, a + 2, a + 3); }
  return geometry.normals({ positions: Float32Array.from(positions), uvs: Float32Array.from(uvs), indices: Uint32Array.from(indices) });
}
const gift = [() => join(...[-1, 1].map((x) => put(paint(join(put(box(0.16, 0.4, 0.2), [0, 0.3, 0]), put(box(0.17, 0.14, 0.36), [0, 0.07, 0.08])), C.yellow), [x * 0.14, 0, 0]))),
  () => join(paint(put(cone(0.035, 0.035, 1.1, 6), [0, 0.55, 0], [0, 0, 0.3]), C.wood), paint(put(geometry.torus({ radius: 0.14, tube: 0.03, tubeSegments: 5, segments: 10 }), [-0.2, 1.1, 0], [Math.PI / 2, 0, 0]), C.brass)),
  () => join(paint(put(geometry.torus({ radius: 0.2, tube: 0.06, tubeSegments: 6, segments: 14 }), [0, 0.08, 0]), C.rope), paint(put(cone(0.05, 0.05, 0.4, 6), [0, 0.3, 0]), C.white), paint(put(ball(0.07, 6), [0, 0.52, 0], undefined, [1, 1.5, 1]), C.lamp, 1))];
export const models = {
  isle: model("isle", isle), tower: model("tower", tower), hut: model("hut", hut), post: model("post", post), bell: model("bell", bell), wood: model("wood", wood), barrel: model("barrel", barrel),
  coat0: model("coat.yellow", () => coat(C.yellow)), coat1: model("coat.red", () => coat(C.coral)), sleeve0: model("sleeve.yellow", () => sleeve(C.yellow, false)), sleeve1: model("sleeve.red", () => sleeve(C.coral, false)),
  staff0: model("staff.yellow", () => sleeve(C.yellow, true)), staff1: model("staff.red", () => sleeve(C.coral, true)), leg: model("leg", leg),
  crab: model("crab", () => crab(false)), claw: model("claw", () => claw(false)), old: model("old", () => crab(true)), oldClaw: model("old.claw", () => claw(true)), shade: model("shade", shade), ship: model("ship", ship), fan: model("fan", fan),
  flame: model("flame", () => paint(ball(0.55, 10), C.lamp, 1)), boots: model("gift.boots", gift[0]!), hook: model("gift.staff", gift[1]!), wick: model("gift.wick", gift[2]!), table: model("table", () => paint(stone(0.9, 0.45, 0.8, 5), C.pale)),
  rock0: model("rock.0", () => paint(boulder(1, 3), (at) => mix(C.wet, C.rock, at[1] + 0.6))), rock1: model("rock.1", () => paint(boulder(1, 8), (at) => mix(C.wet, C.pale, at[1] + 0.4))),
  sea: model("sea", () => geometry.plane({ width: 84, depth: 72, segmentsX: 168, segmentsZ: 144 })),
};
