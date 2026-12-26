// The mountain: a ridge in the snow, a ring of stones, and the cold beacon.
import { defineScene, defineAsset, gen, Quat, Scalar, SeededRng } from "@haniya/engine";
import { Body, Collider } from "@haniya/physics-jolt";
import { addGround, groundMesh, spot, Stage, type Place } from "./land";
import { looks } from "./looks";
import { props } from "./props";
import { layers, mix, noise, rgb } from "./shapes";
import { hearth } from "./vale";

const { smoothstep, lerp } = Scalar;
export const ARENA = { x: 0, z: -34, r: 21, y: 20 }, BEACON = { x: 0, z: -49 };
const ridge = (z: number) => 14 * Math.sin((z - 66) * 0.045);
const climb = (z: number) => ARENA.y * smoothstep(74, -8, z);
export function height(x: number, z: number): number {
  const off = Math.abs(x - ridge(z)), d = Math.hypot(x - ARENA.x, z - ARENA.z), rough = 1.6 * layers(x * 0.09, z * 0.09, 40) - 0.6;
  let h = climb(z) + rough * smoothstep(3, 9, off) - 0.12 * noise(x * 0.4, z * 0.4);
  const west = smoothstep(5, 24, x - ridge(z)), east = smoothstep(6, 26, ridge(z) - x);
  h += east * (16 + 16 * layers(x * 0.05, z * 0.05, 41)) - west * 40;                      // Up on one side, down on the other.
  const flat = 1 - smoothstep(ARENA.r + 3, ARENA.r + 12, d);
  h = lerp(h, ARENA.y + 0.12 * noise(x * 0.3, z * 0.3), flat);
  return h + smoothstep(78, 92, z) * 24;
}
const SNOW = rgb("#e4ecf6"), SHADE = rgb("#b3c2dc"), ROCK = rgb("#5a5e6d"), TRACK = rgb("#a9b2c4");
const color = (x: number, y: number, z: number, steep: number) => {
  let c = mix(SNOW, SHADE, smoothstep(0.35, 0.65, layers(x * 0.1, z * 0.1, 42)));
  c = mix(c, TRACK, (1 - smoothstep(1, 2.6, Math.abs(x - ridge(z)) + (noise(x * 0.6, z * 0.6) - 0.5) * 1.6)) * 0.55 * smoothstep(-14, -8, z));
  return mix(c, ROCK, smoothstep(0.95, 1.35, steep + (noise(x * 0.35, z * 0.35) - 0.5) * 0.7 + (y < -6 ? 0.2 : 0)));
};
const scene = defineScene("summit", (s) => {
  const on = new Stage(s, height, "snowy"), rng = new SeededRng(19n);
  addGround(s, "summit", { half: 96, cells: 128, height, color });
  s.add("peaks", { material: looks.ground, castShadows: false, mesh: defineAsset("peaks", () => gen.mesh(groundMesh(640, 80, (x, z) => { const r = Math.hypot(x, z); return -90 + smoothstep(110, 460, r) * (190 * layers(x * 0.009 + 4, z * 0.009, 50) - 10); }, (x, y, z, steep) => mix(mix(ROCK, SHADE, smoothstep(-40, 20, y)), SNOW, smoothstep(1.5, 0.7, steep + noise(x * 0.05, z * 0.05) * 0.3))))) });
  const wild = new Stage(s.add("wild"), height, "snowy"), free = (x: number, z: number, r: number) => Math.abs(x - ridge(z)) > 3.4 + r && Math.hypot(x - ARENA.x, z - ARENA.z) > ARENA.r + 4 + r && height(x, z) > -4;
  for (let i = 0; i < 420; i++) { const x = ridge(0) + (rng.next() * 2 - 1) * 60, z = 88 - rng.next() * 150; if (free(x, z, 1) && rng.next() < 0.75 * smoothstep(-30, 40, z) + 0.12 && x < ridge(z) + 11) wild.set(rng.next() < 0.6 ? "pine0" : "pine1", x, z, { turn: rng.next() * 6.3, scale: 0.7 + rng.next() * 0.7 }); }
  for (let i = 0; i < 90; i++) { const x = (rng.next() * 2 - 1) * 50, z = 80 - rng.next() * 150, size = 0.5 + rng.next() ** 2 * 2.6; if (free(x, z, size) && Math.hypot(height(x + 0.5, z) - height(x - 0.5, z), height(x, z + 0.5) - height(x, z - 0.5)) < 1.1) wild.set((["rock0", "rock1", "rock2"] as const)[i % 3]!, x, z, { turn: rng.next() * 6.3, scale: size, sink: size * 0.35 }); }
  // The ring of stones, and what is left of the temple.
  for (let i = 0; i < 12; i++) { const a = (i / 12) * Math.PI * 2 + 0.26; if (Math.abs(a - Math.PI / 2) < 0.4) continue; on.set("standing", ARENA.x + Math.cos(a) * (ARENA.r + 0.8), ARENA.z + Math.sin(a) * (ARENA.r + 0.8), { turn: -a + Math.PI / 2, scale: 1.45 + (i % 3) * 0.15, tilt: [i % 4 === 1 ? 0.1 : 0, i % 5 === 2 ? -0.12 : 0], name: `ring${i}` }); }
  on.set("arch", ridge(-6), -7.5, { scale: 1.25 }); on.set("stump", 5.5, -5, {}); on.set("column", -6.5, -4, { tilt: [0, 0.12] });
  for (const [z, side] of [[52, 1], [36, -1], [18, 1]] as const) on.set("stump", ridge(z) + side * 4, z, { turn: z });
  const base = s.add("beacon", { position: [BEACON.x, ARENA.y, BEACON.z] });
  base.add("steps", { mesh: gen.cylinder({ radiusBottom: 5.2, radiusTop: 4.6, height: 0.7, segments: 10 }), material: looks.snowy, position: [0, 0.25, 0], tint: [0.32, 0.33, 0.38, 1] }).with(Collider, { shape: "hull", layer: "still" });
  base.add("bowl", { mesh: props.brazier, material: looks.plain, position: [0, 0.6, 0], scale: 2.1 }).with(Collider, { shape: "hull", layer: "prop" }).add("coals", { mesh: props.coals, material: looks.plain, position: [0, 1.7, 0], scale: [3, 2.2, 3], tint: [0.02, 0.02, 0.03, 1] });
  // One that cannot be seen holds back those who would fall off the edge.
  for (let i = 0; i < 24; i++) { const a = (i / 24) * Math.PI * 2; if (Math.abs(a - Math.PI / 2) > 0.24) s.add("edge", { position: [ARENA.x + Math.cos(a) * (ARENA.r + 1.4), ARENA.y + 3, ARENA.z + Math.sin(a) * (ARENA.r + 1.4)], rotation: [0, Math.sin((-a + Math.PI / 2) / 2), 0, Math.cos((-a + Math.PI / 2) / 2)] }).with(Collider, { size: [6.2, 8, 0.6], layer: "edge" }); }
  for (let z = 72; z > -8; z -= 5) for (const side of [-1, 1]) s.add("edge", { position: [ridge(z) + side * (side > 0 ? 6.6 : 8.5), climb(z) + 2, z], rotation: [0, Math.sin(Math.atan(-Math.cos((z - 66) * 0.045) * 0.63) / -2), 0, Math.cos(Math.atan(-Math.cos((z - 66) * 0.045) * 0.63) / -2)] }).with(Collider, { size: [0.5, 12, 6.4], layer: "edge" });
  // Rises behind those who enter the ring.
  const ice = s.add("wall", { position: [0, ARENA.y - 7, ARENA.z + ARENA.r + 1] }).with(Body, { kind: "kinematic" }).with(Collider, { size: [13, 6, 1], center: [0, 2, 0], layer: "still" });
  for (let i = 0; i < 9; i++) ice.add("spike", { mesh: props.spear, material: looks.plain, position: [(i - 4) * 1.35, 1.2 + (i % 3) * 0.4, (i % 2) * 0.5], rotation: Quat.fromEuler((i % 3 - 1) * 0.15, i, Math.PI + (i % 4 - 1.5) * 0.1), scale: [3.2, 3 + (i % 3) * 0.6, 3.2] });
  hearth(on, 0, ridge(64) - 2.6, 64); hearth(on, 1, ridge(2) + 3, 2);
}, { place: false });
const guard = (kind: "husk" | "slinger" | "brute", x: number, z: number, group: string, turn = 0) => ({ kind, at: spot(height, ridge(z) + x, z, 0.05), group, turn });
export const summit: Place = {
  name: "summit", scene, start: spot(height, ridge(70), 70, 0.05), facing: Math.PI, floor: -10, hearths: [spot(height, ridge(64) - 0.8, 64), spot(height, ridge(2) + 1.4, 2)],
  spots: [guard("husk", 1, 46, "low"), guard("husk", -2, 43, "low"), guard("slinger", 0, 34, "low"), guard("brute", 0, 24, "mid"), guard("slinger", 2, 17, "mid"), guard("husk", -1, 14, "mid"),
    { kind: "warden", at: [ARENA.x, ARENA.y + 0.1, ARENA.z - 6], group: "warden", wake: 15 }],
};
