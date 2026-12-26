// Everybody in the game, made of code: one kind of skeleton in several sizes, and what they wear on it.
import { geometry, gen, defineAsset, Vec3, type ContentNode, type JointDesc, type Mesh } from "@haniya/engine";
import { placesOf } from "@haniya/animation-gltf";
import { clipsFor } from "./moves";
import { ball, between, box, boulder, dent, facets, limb, mix, paint, put, rgb, stone, type Rgb, round } from "./shapes";

export interface Build { /** Metres from the ground to the hips. */ leg: number; body: number; arm: number; wide: number; head: number }
/** At rest: looking along +z, the arms down. The right hand is at -x. */
export function skeleton(b: Build): JointDesc[] {
  const side = (s: "L" | "R"): JointDesc[] => {
    const x = s === "L" ? 1 : -1;
    return [
      { name: `UpperArm.${s}`, parent: "Chest", position: [b.wide * x, b.body * 0.36, 0] }, { name: `LowerArm.${s}`, parent: `UpperArm.${s}`, position: [0, -b.arm * 0.5, 0] },
      { name: `Hand.${s}`, parent: `LowerArm.${s}`, position: [0, -b.arm * 0.46, 0] },
      { name: `UpperLeg.${s}`, parent: "Hips", position: [b.wide * 0.52 * x, -b.leg * 0.05, 0] }, { name: `LowerLeg.${s}`, parent: `UpperLeg.${s}`, position: [0, -b.leg * 0.44, 0] },
      { name: `Foot.${s}`, parent: `LowerLeg.${s}`, position: [0, -b.leg * 0.44, 0] },
    ];
  };
  return [
    { name: "Hips", position: [0, b.leg, 0] }, { name: "Spine", parent: "Hips", position: [0, b.body * 0.2, 0] }, { name: "Chest", parent: "Spine", position: [0, b.body * 0.35, 0] },
    { name: "Head", parent: "Chest", position: [0, b.body * 0.5, 0.01] }, ...side("L"), ...side("R"),
    { name: "Cape", parent: "Chest", position: [0, b.body * 0.3, -b.wide * 0.55] }, { name: "Cape2", parent: "Cape", position: [0, -b.body * 0.75, -0.06] },
  ];
}

type Weigh = (at: Vec3) => readonly (readonly [string, number])[];
/** Collects parts, each held by one joint or by several, into one mesh with a skin. */
class Body {
  readonly at: Record<string, Vec3>;
  #parts: { mesh: Mesh; weigh: Weigh }[] = [];
  constructor(readonly joints: JointDesc[]) { const places = placesOf(joints); this.at = Object.fromEntries(joints.map((j, i) => [j.name, places[i]!])); }
  add(joint: string | Weigh, mesh: Mesh): this { this.#parts.push({ mesh, weigh: typeof joint === "string" ? () => [[joint, 1]] : joint }); return this; }
  /** A point beside a joint. */
  by(joint: string, x: number, y: number, z: number): Vec3 { return Vec3.add(this.at[joint]!, [x, y, z]); }
  asset(name: string): ContentNode {
    const mesh = geometry.merge(this.#parts.map((p) => p.mesh)), count = mesh.positions.length / 3, joints = new Uint16Array(count * 4), weights = new Float32Array(count * 4);
    const number = Object.fromEntries(this.joints.map((j, i) => [j.name, i]));
    let v = 0;
    for (const p of this.#parts) for (let i = 0; i < p.mesh.positions.length / 3; i++, v++) {
      const own = p.weigh([...p.mesh.positions.subarray(i * 3, i * 3 + 3)] as Vec3), sum = own.reduce((s, w) => s + w[1], 0);
      own.forEach(([joint, w], k) => { joints[v * 4 + k] = number[joint]!; weights[v * 4 + k] = w / sum; });
    }
    return gen.rig(gen.mesh({ ...mesh, skin: { joints, weights } }, { key: `${name}.shape` }), { joints: this.joints, clips: clipsFor(this.joints) });
  }
}

const ICE = rgb("#9fd8f2"), DEEP = rgb("#3f6f94"), COLD = rgb("#6ff0ff");
/** Arms and legs from joint to joint. */
function limbs(b: Body, thick: number, arm: Rgb, leg: Rgb, boot: Rgb, rough = 0): void {
  const bar = (from: string, to: Vec3, below: number, above: number, c: Rgb) => { const m = between(limb(below, above), b.at[from]!, to); return paint(rough ? facets(dent(m, rough, 3)) : m, c); };
  for (const s of ["L", "R"]) {
    b.add(`UpperArm.${s}`, bar(`UpperArm.${s}`, b.at[`LowerArm.${s}`]!, thick * 1.15, thick * 0.95, arm)).add(`UpperArm.${s}`, paint(put(ball(thick * 1.3), b.at[`UpperArm.${s}`]!), arm));
    b.add(`LowerArm.${s}`, bar(`LowerArm.${s}`, b.at[`Hand.${s}`]!, thick * 0.95, thick * 0.75, arm)).add(`LowerArm.${s}`, paint(put(ball(thick * 0.97), b.at[`LowerArm.${s}`]!), arm));
    b.add(`Hand.${s}`, paint(put(ball(thick * 1.05), b.by(`Hand.${s}`, 0, -thick * 0.6, 0), undefined, [0.8, 1.15, 1]), boot));
    b.add(`UpperLeg.${s}`, bar(`UpperLeg.${s}`, b.at[`LowerLeg.${s}`]!, thick * 1.65, thick * 1.2, leg));
    b.add(`LowerLeg.${s}`, bar(`LowerLeg.${s}`, b.at[`Foot.${s}`]!, thick * 1.2, thick * 0.95, boot)).add(`LowerLeg.${s}`, paint(put(ball(thick * 1.22), b.at[`LowerLeg.${s}`]!), leg));
    b.add(`Foot.${s}`, paint(put(box(thick * 1.9, thick * 1.3, thick * 4), b.by(`Foot.${s}`, 0, -b.at[`Foot.${s}`]![1] + thick * 0.65, thick * 0.9)), boot));
  }
}
const eyes = (b: Body, x: number, y: number, z: number, size: number, c: Rgb) => { for (const s of [1, -1]) b.add("Head", paint(put(box(size * 1.5, size, size), b.by("Head", x * s, y, z), [0, 0.25 * s, 0]), c, 0.95)); };

/** A sheet of cloth around the body: from `top` down to `low`, open at the front by `gap` radians, with folds. */
function cloth(top: number, low: number, r0: number, r1: number, gap: number, color: Rgb, hem: Rgb): Mesh {
  const around = 28, down = 9, positions: number[] = [], indices: number[] = [];
  for (let j = 0; j <= down; j++) for (let i = 0; i <= around; i++) {
    const t = j / down, a = Math.PI / 2 + gap / 2 + (i / around) * (2 * Math.PI - gap), fold = 1 + 0.07 * t * Math.sin(a * 9) + 0.03 * t * Math.sin(a * 5 + 1), r = (r0 + (r1 - r0) * (r0 < 0.1 ? Math.sin(t * Math.PI / 2) : t ** 0.8)) * fold;
    positions.push(Math.cos(a) * r * 1.12, top + (low - top) * t - 0.03 * t * Math.sin(a * 4.5), Math.sin(a) * r * 0.9);
  }
  for (let j = 0; j < down; j++) for (let i = 0; i < around; i++) { const o = j * (around + 1) + i; indices.push(o, o + 1, o + around + 1, o + 1, o + around + 2, o + around + 1); }
  return paint(geometry.normals({ positions: Float32Array.from(positions), indices: Uint32Array.from(indices) }), (at) => { const t = (at[1] - top) / (low - top); return t > 0.93 ? hem : mix(color, mix(color, [0, 0, 0], 0.45), t * 0.8); });
}

function wayfarer(): ContentNode {
  const b = new Body(skeleton({ leg: 0.86, body: 0.56, arm: 0.56, wide: 0.19, head: 0.13 }));
  const red = rgb("#a8392b"), dark = rgb("#33272b"), sand = rgb("#c9a878"), gold = rgb("#e6b45a"), iron = rgb("#c4ccd2");
  limbs(b, 0.055, rgb("#5a4a44"), dark, rgb("#4a352b"));
  b.add("Hips", paint(put(ball(0.17), b.by("Hips", 0, 0.02, 0), undefined, [1.05, 0.8, 0.8]), dark)).add("Chest", paint(put(ball(0.2, 10), b.by("Chest", 0, 0.05, 0), undefined, [1.05, 1.25, 0.8]), sand));
  b.add("Spine", paint(put(limb(0.15, 0.17, 10), b.by("Spine", 0, 0.03, 0), undefined, [1, 0.26, 0.8]), sand)).add("Hips", paint(put(geometry.torus({ radius: 0.165, tube: 0.026, segments: 14, tubeSegments: 6 }), b.by("Hips", 0, 0.1, 0), undefined, [1, 1, 0.82]), dark));
  // The cloak: held by the chest above, and moved by legs and wind below.
  const top = b.at["Chest"]![1] + 0.235, low = 0.42, weigh: Weigh = ([x, y, z]) => {
    const t = Math.min(1, Math.max(0, (top - y) / (top - low))), back = Math.min(1, Math.max(0, 0.5 - z * 3));
    const legs = Math.max(0, t - 0.55) * 1.2 * (1 - back * 0.7), left = Math.min(1, Math.max(0, 0.5 + x * 4)), cape = Math.min(1, t * 2.2) * back;
    return cape > 0.5 ? [["Chest", Math.max(0, 1 - t * 1.6)], ["Cape", cape * (1 - t)], ["Cape2", cape * t]] : [["Chest", 1 - t * 0.85], ["Hips", t * 0.6 + 0.01], ["UpperLeg.L", legs * left], ["UpperLeg.R", legs * (1 - left)]];
  };
  b.add(weigh, cloth(top - 0.03, low, 0.17, 0.36, 2.3, red, gold));
  // And a mantle over the shoulders, that arms lift.
  const chest = b.at["Chest"]!;
  b.add(([x, y]) => { const t = Math.min(1, Math.max(0, (top - y) / 0.26)), out = Math.min(1, Math.max(0, Math.abs(x) * 6 - 0.5)) * t * 0.55; return [["Chest", 1 - out], [x > 0 ? "UpperArm.L" : "UpperArm.R", out + 0.001]]; },
    cloth(top + 0.01, chest[1] - 0.03, 0.09, 0.285, 0.5, mix(red, [0, 0, 0], 0.12), gold));
  b.add("Chest", paint(put(geometry.torus({ radius: 0.115, tube: 0.05, segments: 14, tubeSegments: 7 }), b.by("Chest", 0, 0.225, 0.01), [0.15, 0, 0]), mix(red, [0, 0, 0], 0.25)));
  // A hood with nothing but two small lights in it.
  const head = b.at["Head"]!, hood = geometry.transform(ball(0.155, 14), { scale: [0.95, 1.12, 1.08] });
  for (let i = 0; i < hood.positions.length; i += 3) if (hood.positions[i + 2]! > 0.07) { const d = Math.hypot(hood.positions[i]!, hood.positions[i + 1]! * 0.8); hood.positions[i + 2]! -= Math.max(0, 0.11 - d) * 1.5; } else if (hood.positions[i + 1]! > 0.02) hood.positions[i + 2]! -= 0.05 * Math.max(0, -hood.positions[i + 2]! * 6);
  b.add("Head", paint(put(round(hood), Vec3.add(head, [0, 0.1, 0])), (at, n) => (Math.hypot(at[0], (at[1] - head[1] - 0.1) * 0.8) < 0.085 && at[2] > 0.02 && n[2] > -0.2 ? rgb("#120d10") : red)));
  eyes(b, 0.04, 0.105, 0.085, 0.017, rgb("#ffd98a"));
  // The sword, and a lantern at the belt.
  const hand = b.by("Hand.R", 0, -0.04, 0), blade = facets(put(limb(0.034, 0.012, 4), [hand[0], hand[1], hand[2] + 0.55], [Math.PI / 2, 0, 0], [0.45, 0.9, 1]));
  b.add("Hand.R", paint(blade, iron)).add("Hand.R", paint(put(box(0.17, 0.03, 0.04), [hand[0], hand[1], hand[2] + 0.09]), gold)).add("Hand.R", paint(put(limb(0.018, 0.018), hand, [Math.PI / 2, 0, 0], [1, 0.2, 1]), dark)).add("Hand.R", paint(put(ball(0.028), [hand[0], hand[1], hand[2] - 0.11]), gold));
  const lamp = b.by("Hips", 0.2, -0.04, 0.05);
  b.add("Hips", paint(put(limb(0.035, 0.035, 6), lamp, undefined, [1, 0.085, 1]), rgb("#ff9a3c"), 0.9)).add("Hips", paint(put(limb(0.045, 0.02, 6), Vec3.add(lamp, [0, 0.055, 0]), undefined, [1, 0.03, 1]), dark)).add("Hips", paint(put(limb(0.045, 0.045, 6), Vec3.add(lamp, [0, -0.048, 0]), undefined, [1, 0.016, 1]), dark));
  return b.asset("wayfarer");
}

const shard = (length: number, thick: number, seed: number) => facets(dent(put(geometry.cylinder({ radiusBottom: thick, radiusTop: 0, height: length, segments: 5 }), [0, length * 0.45, 0]), thick * 0.25, seed));
const iced = (at: Vec3, n: Vec3): Rgb => mix(DEEP, ICE, 0.45 + n[1] * 0.35 + at[1] * 0.1);

/** Those whom the frost took: dead wood and ice around a cold light. */
function husk(name: string, build: Build, thick: number, arms: "blade" | "staff" | "club"): ContentNode {
  const b = new Body(skeleton(build)), bark = rgb("#4b4544"), pale = rgb("#6d6a70"), w = build.wide;
  limbs(b, thick, bark, bark, pale, thick * 0.22);
  const heavy = arms === "club";
  b.add("Hips", paint(facets(dent(put(ball(w * 0.95), b.by("Hips", 0, 0.02, 0), undefined, [1, 0.75, 0.75]), 0.02, 5)), bark));
  b.add("Spine", paint(facets(dent(put(limb(w * 0.62, w * 0.75, 8), b.by("Spine", 0, build.body * 0.08, 0), undefined, [1, build.body * 0.5, 0.8]), 0.02, 6)), bark));
  b.add("Chest", paint(facets(dent(put(ball(w * 1.15, 9), b.by("Chest", 0, build.body * 0.14, 0), undefined, [1.02, heavy ? 1.05 : 1.2, 0.66]), w * 0.12, 7)), (at, n) => (n[1] > 0.55 ? mix(ICE, [1, 1, 1], 0.4) : pale)));
  b.add("Chest", paint(put(ball(w * 0.3), b.by("Chest", 0, build.body * 0.12, w * 0.66), undefined, [1, 1.5, 0.6]), COLD, 0.9));
  // Ice grows out of the back and the shoulders.
  for (let i = 0; i < (heavy ? 9 : 5); i++) {
    const s = i % 2 ? 1 : -1, x = s * w * (0.35 + 0.18 * i % 0.8), long = (heavy ? 0.5 : 0.3) * (0.7 + (i % 3) * 0.25) * (w / 0.2);
    b.add("Chest", paint(put(shard(long, w * 0.26, i), b.by("Chest", x, build.body * 0.3, -w * 0.4), [-0.7 - 0.15 * (i % 3), 0, -s * (0.35 + 0.12 * i)]), iced, 0.12));
  }
  b.add("Head", paint(facets(dent(put(ball(build.head, 8), b.by("Head", 0, build.head * 0.75, 0.02), undefined, [0.85, 1.15, 0.95]), build.head * 0.12, 8)), (_, n) => (n[1] > 0.5 ? mix(ICE, [1, 1, 1], 0.4) : pale)));
  eyes(b, build.head * 0.36, build.head * 0.8, build.head * 0.86, build.head * 0.16, COLD);
  if (arms === "staff") for (let i = 0; i < 5; i++) b.add("Head", paint(put(shard(0.24 - Math.abs(i - 2) * 0.05, 0.03, i + 20), b.by("Head", (i - 2) * 0.05, build.head * 1.5, -0.03), [-0.35, 0, (2 - i) * 0.24]), iced, 0.2));
  const hand = b.by("Hand.R", 0, -thick * 0.6, 0);
  if (arms === "blade") b.add("Hand.R", paint(facets(dent(put(limb(0.055, 0.02, 4), [hand[0], hand[1], hand[2] + 0.45], [Math.PI / 2, 0, 0], [0.4, 0.95, 1.2]), 0.012, 9)), (at) => mix(DEEP, ICE, (at[2] - 0.1) * 1.4), 0.1));
  if (arms === "staff") b.add("Hand.R", paint(between(limb(0.022, 0.018, 6), [hand[0], hand[1] - 0.75, hand[2]], [hand[0], hand[1] + 0.75, hand[2]]), bark)).add("Hand.R", paint(put(boulder(0.09, 4), [hand[0], hand[1] + 0.82, hand[2]]), COLD, 0.75));
  if (heavy) b.add("Hand.R", paint(facets(dent(between(limb(0.05, 0.075, 6), [hand[0], hand[1], hand[2] - 0.25], [hand[0], hand[1], hand[2] + 0.95]), 0.012, 3)), bark)).add("Hand.R", paint(put(stone(0.42, 0.42, 0.6, 12, 0.12), [hand[0], hand[1], hand[2] + 1.1]), (_, n) => (n[1] > 0.4 ? ICE : pale)));
  return b.asset(name);
}

/** The Warden of Frost: twice as tall as anybody, in old armour. */
function warden(): ContentNode {
  const build = { leg: 1.75, body: 1.35, arm: 1.5, wide: 0.52, head: 0.3 }, b = new Body(skeleton(build)), iron = rgb("#515a6b"), edge = rgb("#a9906a"), bone = rgb("#8e939c");
  limbs(b, 0.15, rgb("#3b3d49"), rgb("#33343f"), iron, 0.012);
  const plate = (joint: string, m: Mesh, c: Rgb = iron) => b.add(joint, paint(facets(m), (_, n) => (n[1] > 0.6 ? mix(c, ICE, 0.55) : c)));
  plate("Hips", put(ball(0.5, 9), b.by("Hips", 0, 0.05, 0), undefined, [1, 0.7, 0.8]), rgb("#33343f"));
  plate("Spine", put(limb(0.36, 0.46, 9), b.by("Spine", 0, 0.12, 0), undefined, [1, 0.7, 0.8]), rgb("#33343f"));
  plate("Chest", dent(put(ball(0.62, 11), b.by("Chest", 0, 0.2, 0.02), undefined, [1.12, 1.05, 0.85]), 0.03, 2));
  b.add("Chest", paint(put(ball(0.16), b.by("Chest", 0, 0.16, 0.5), undefined, [1, 1.7, 0.6]), COLD, 0.95));
  for (const s of [1, -1]) b.add("Chest", paint(put(box(0.05, 0.85, 0.05), b.by("Chest", 0.2 * s, 0.2, 0.5), [0.1, 0, 0.35 * s]), edge));
  for (const s of ["L", "R"] as const) {
    const x = s === "L" ? 1 : -1;
    plate(`UpperArm.${s}`, dent(put(ball(0.33, 9), b.by(`UpperArm.${s}`, 0.08 * x, 0.06, 0), undefined, [1.1, 0.85, 1]), 0.03, 4));
    for (let i = 0; i < 3; i++) b.add(`UpperArm.${s}`, paint(put(shard(0.75 - i * 0.14, 0.12, i + 40), b.by(`UpperArm.${s}`, (0.02 + i * 0.12) * x, 0.24 - i * 0.05, -0.1), [-0.3, 0, -x * (0.2 + 0.4 * i)]), iced, 0.15));
    plate(`LowerArm.${s}`, put(limb(0.17, 0.24, 7), b.by(`LowerArm.${s}`, 0, -0.38, 0), undefined, [1, 0.5, 1]));
    plate(`LowerLeg.${s}`, put(limb(0.19, 0.25, 7), b.by(`LowerLeg.${s}`, 0, -0.4, 0.02), undefined, [1, 0.72, 1]));
  }
  plate("Head", dent(put(ball(0.3, 9), b.by("Head", 0, 0.26, 0.04), undefined, [0.85, 1.2, 0.95]), 0.02, 5), bone);
  b.add("Head", paint(put(box(0.1, 0.36, 0.06), b.by("Head", 0, 0.2, 0.31)), iron));
  eyes(b, 0.11, 0.3, 0.29, 0.05, COLD);
  for (let i = 0; i < 9; i++) { const a = (i / 9) * Math.PI * 2; b.add("Head", paint(put(shard(i % 2 ? 0.42 : 0.62, 0.075, i + 60), b.by("Head", Math.cos(a) * 0.22, 0.44, Math.sin(a) * 0.22 + 0.02), [Math.sin(a) * 0.4, 0, -Math.cos(a) * 0.4]), iced, 0.25)); }
  // A torn cape, and the hammer.
  const top = b.at["Chest"]![1] + 0.42, weigh: Weigh = ([, y]) => { const t = Math.min(1, Math.max(0, (top - y) / 2.2)); return [["Chest", Math.max(0, 1 - t * 2.5) + 0.01], ["Cape", Math.min(1, t * 2.5) * (1 - t)], ["Cape2", Math.min(1, t * 2.5) * t]]; };
  b.add(weigh, cloth(top, 0.75, 0.45, 0.85, 3.4, rgb("#2b3550"), rgb("#8fb7cc")));
  const hand = b.by("Hand.R", 0, -0.09, 0);
  b.add("Hand.R", paint(between(limb(0.055, 0.055, 7), [hand[0], hand[1], hand[2] - 0.7], [hand[0], hand[1], hand[2] + 1.7]), rgb("#3a2f2c")));
  b.add("Hand.R", paint(put(stone(1.25, 0.62, 0.62, 77, 0.06), [hand[0], hand[1], hand[2] + 1.75]), (_, n) => (n[1] > 0.4 ? mix(iron, ICE, 0.5) : iron)));
  for (const s of [1, -1]) b.add("Hand.R", paint(put(shard(0.55, 0.2, 80 + s), [hand[0] + 0.55 * s, hand[1], hand[2] + 1.75], [0, 0, -s * Math.PI / 2]), iced, 0.3)).add("Hand.R", paint(put(box(0.09, 0.7, 0.7), [hand[0] + 0.42 * s, hand[1], hand[2] + 1.75]), edge));
  return b.asset("warden");
}

const HUSK: Build = { leg: 0.88, body: 0.58, arm: 0.66, wide: 0.19, head: 0.125 };
export const figures = {
  wayfarer: defineAsset("wayfarer", wayfarer),
  husk: defineAsset("husk", () => husk("husk", HUSK, 0.052, "blade")),
  slinger: defineAsset("slinger", () => husk("slinger", { leg: 0.98, body: 0.54, arm: 0.7, wide: 0.17, head: 0.12 }, 0.043, "staff")),
  brute: defineAsset("brute", () => husk("brute", { leg: 1.0, body: 0.95, arm: 1.15, wide: 0.42, head: 0.19 }, 0.115, "club")),
  warden: defineAsset("warden", warden),
};
export type Figure = keyof typeof figures;
