// The valley in autumn: a road over a gorge, a camp, two old stones to wake, and the mound with the barrow.
import { defineScene, defineAsset, gen, Quat, Scalar, SeededRng } from "@haniya/engine";
import { Body, Collider } from "@haniya/physics-jolt";
import { Block, Ground } from "@haniya/navigation-recast";
import { addGround, groundMesh, spot, Stage, type Place } from "./land";
import { looks } from "./looks";
import { props } from "./props";
import { layers, mix, noise, rgb } from "./shapes";

const { smoothstep, lerp } = Scalar, HALF = 100;
/** Where the road is, for every z. */
const road = (z: number) => 9 * Math.sin(z * 0.045) + 3 * Math.sin(z * 0.11 + 1);
const gorge = (x: number) => 2.4 * Math.sin(x * 0.09);
const WINCH: readonly [number, number] = [-33, 24], STONES = [[-36, -34], [37, -40]] as const, DOOR = [road(-74), -74] as const;
/** The middle of the bridge over the gorge, and how far it is raised at first. */
export const BRIDGE = { x: road(0), z: gorge(road(0)) }, RAISED = 1.42;
/** How it lies when it is down. */
export const lying = (): number => Math.asin((height(BRIDGE.x, BRIDGE.z - 7.2) - height(BRIDGE.x, BRIDGE.z + 8)) / 14);
export { WINCH, STONES, DOOR };
const bump = (x: number, z: number, at: readonly [number, number], r: number, soft: number) => 1 - smoothstep(r, r + soft, Math.hypot(x - at[0], z - at[1]));
export function height(x: number, z: number): number {
  let h = 5.5 * (layers(x * 0.028 + 3, z * 0.028) - 0.4) + 1.1 * noise(x * 0.13, z * 0.13, 4);
  h = lerp(h, 0.6 + 0.8 * Math.sin(z * 0.05), 0.85 * (1 - smoothstep(3, 14, Math.abs(x - road(z)))));
  h = lerp(h, 6.2, bump(x, z, WINCH, 7, 13)); h = lerp(h, 4.2, bump(x, z, STONES[0], 7, 10)); h = lerp(h, 2.2, bump(x, z, STONES[1], 10, 9));
  // The mound over the barrow, with a forecourt before its door.
  h = lerp(h, 9.5 - 0.02 * (x - DOOR[0]) ** 2, bump(x, z, [DOOR[0], -88], 6, 13)); h = lerp(h, 0.4, smoothstep(5, 3.4, Math.abs(x - DOOR[0])) * smoothstep(-79, -76.4, z) * smoothstep(-50, -62, z));
  const cut = (1 - smoothstep(3.6, 5.8, Math.abs(z - gorge(x)) + 1.5 * noise(x * 0.3, z * 0.3) - 0.75)) * (1 - smoothstep(64, 74, Math.abs(x)));
  h = lerp(h, -13 + noise(x * 0.2, z * 0.2) * 1.5, cut);
  const edge = Math.max(Math.abs(x) - 58 - 8 * noise(z * 0.05, 3), Math.abs(z) - 84 - 5 * noise(x * 0.06, 7));
  return h + (cut > 0.5 ? 0 : 1) * smoothstep(0, 26, edge) * (26 + 14 * layers(x * 0.05, z * 0.05, 9));
}
const DRY = rgb("#a98f4e"), GREEN = rgb("#7f8541"), RUST = rgb("#9a6236"), DIRT = rgb("#8a6c4c"), ROCK = rgb("#7c7873"), DEEP = rgb("#4a4e55");
const roads = (x: number, z: number) => 1 - smoothstep(1.3, 2.7, Math.abs(x - road(z)) + (noise(x * 0.5, z * 0.5) - 0.5) * 1.4);
const color = (x: number, y: number, z: number, steep: number) => {
  let c = mix(mix(GREEN, DRY, smoothstep(0.35, 0.62, layers(x * 0.07, z * 0.07, 2))), RUST, smoothstep(0.55, 0.75, noise(x * 0.11, z * 0.11, 6)) * 0.7);
  c = mix(c, DIRT, roads(x, z) * 0.9); c = mix(c, ROCK, smoothstep(0.75, 1.15, steep + (noise(x * 0.4, z * 0.4) - 0.5) * 0.35));
  return mix(c, DEEP, smoothstep(-3, -9, y));
};
const steepAt = (x: number, z: number) => Math.hypot(height(x + 0.5, z) - height(x - 0.5, z), height(x, z + 0.5) - height(x, z - 0.5));

const scene = defineScene("vale", (s) => {
  const rng = new SeededRng(7n), on = new Stage(s, height, "mossy");
  addGround(s, "vale", { half: HALF, cells: 134, height, color, grass: { colors: [rgb("#c2a253"), rgb("#99914a"), rgb("#b97c3c")], per: 1500, grows: (x, z) => (steepAt(x, z) > 0.6 || height(x, z) < -1 ? 0 : (1 - roads(x, z)) * (0.25 + 0.95 * smoothstep(0.3, 0.6, layers(x * 0.09, z * 0.09, 12)))) } });
  // Far mountains, one of them with the dark beacon.
  s.add("mountains", { material: looks.ground, castShadows: false, mesh: defineAsset("mountains", () => gen.mesh(groundMesh(620, 76, (x, z) => { const r = Math.hypot(x, z), one = 190 * Math.max(0, 1 - Math.hypot(x - 40, z + 430) / 230) ** 1.5; return r < 150 ? -60 : -40 + smoothstep(140, 420, r) * (150 * layers(x * 0.011, z * 0.011, 20) + 10) + one; }, (_, y, __, steep) => mix(mix(rgb("#66705c"), rgb("#6e7480"), smoothstep(20, 60, y)), [0.85, 0.9, 1], smoothstep(75, 110, y) * smoothstep(1.6, 0.8, steep))))) });
  s.add("water", { material: { baseColor: [0.05, 0.16, 0.2, 1], roughness: 0.08, metallic: 0 }, mesh: gen.box({ width: 210, height: 0.1, depth: 24 }), position: [0, -11.4, 0], castShadows: false });

  const free = (x: number, z: number, r: number) => Math.abs(x - road(z)) > 3.6 + r && Math.abs(z - gorge(x)) > 9 + r && height(x, z) > -1 && steepAt(x, z) < 0.9 && [WINCH, ...STONES].every((p) => Math.hypot(x - p[0], z - p[1]) > 8 + r) && Math.hypot(x - DOOR[0], z + 66) > 11 + r;
  const trees = s.add("trees"), forest = new Stage(trees, height, "leaves");
  for (let i = 0; i < 900 && trees; i++) {
    const x = (rng.next() * 2 - 1) * 82, z = (rng.next() * 2 - 1) * 94;
    if (!free(x, z, 1) || layers(x * 0.05, z * 0.05, 31) < 0.47 + rng.next() * 0.1) continue;
    const kind = rng.next(); forest.set(kind < 0.4 ? "tree0" : kind < 0.75 ? "tree1" : "tree2", x, z, { turn: rng.next() * 6.3, scale: 0.8 + rng.next() * 0.5, tilt: [(rng.next() - 0.5) * 0.1, (rng.next() - 0.5) * 0.1] });
  }
  for (let i = 0; i < 160; i++) { const x = (rng.next() * 2 - 1) * 66, z = (rng.next() * 2 - 1) * 88; if (free(x, z, 0)) forest.set("bush", x, z, { turn: rng.next() * 6.3, scale: 0.6 + rng.next() * 0.8, soft: true }); }
  const rocks = new Stage(s.add("rocks"), height, "mossy");
  for (let i = 0; i < 120; i++) { const x = (rng.next() * 2 - 1) * 70, z = (rng.next() * 2 - 1) * 90, size = 0.4 + rng.next() ** 3 * 2.6; if (free(x, z, size)) rocks.set((["rock0", "rock1", "rock2"] as const)[i % 3]!, x, z, { turn: rng.next() * 6.3, scale: size, sink: size * 0.3 }); }
  for (let x = -62; x < 64; x += 7.5) for (const side of [1, -1]) if (Math.abs(x - road(0)) > 7) rocks.set("cliff", x + rng.next() * 3, gorge(x) + side * (7.6 + rng.next()), { y: -7, turn: rng.next() * 6.3, scale: 0.9 + rng.next() * 0.35 });

  // The road: ruins of those who kept it.
  const ruin = new Stage(s.add("ruins"), height, "mossy");
  ruin.set("arch", road(52), 52, { turn: 0.1 }); ruin.set("broken", road(52) + 6.6, 52.6, { turn: 0.1 }); ruin.set("low", road(52) - 5.6, 51.4, { turn: 0.25 });
  ruin.set("broken", road(30) + 9, 33, { turn: 1.2 }); ruin.set("low", road(30) + 7, 25, { turn: -0.5 }); ruin.set("low", road(30) - 6.5, 30, { turn: 1.4 });
  for (const [x, z, t] of [[-6, 5, 0.3], [6, 5, -0.2], [-6, -5, 0.2], [6, -5, -0.4]] as const) ruin.set("low", STONES[1][0] + x * 1.1, STONES[1][1] + z * 1.2, { turn: t + (x * z > 0 ? 0.8 : -0.8) });
  for (let i = 0; i < 7; i++) { const a = (i / 7) * 6.283 + 0.4; ruin.set(i % 3 === 2 ? "stump" : "column", STONES[1][0] + Math.cos(a) * 9, STONES[1][1] + Math.sin(a) * 9, { turn: a, tilt: [0, i === 3 ? 0.1 : 0] }); }
  for (const side of [-1, 1]) { for (const z of [-54, -60, -66]) ruin.set(z === -60 && side > 0 ? "stump" : "column", DOOR[0] + side * 6.4, z, { turn: z }); ruin.set("wall", DOOR[0] + side * 5.4, -75.6, { turn: side * 0.12, y: 0.3 }); }
  ruin.set("arch", DOOR[0], -75.4, { y: 0.4, scale: 0.92 }); ruin.set("beam", DOOR[0], -75.2, { y: 5.4 });
  s.add("way", { mesh: gen.box({ width: 4, height: 4.4, depth: 3 }), material: { baseColor: [0.005, 0.006, 0.008, 1], roughness: 1 }, position: [DOOR[0], 2.4, -78.2] }).with(Collider, { layer: "still" });

  // What the game brings to life.
  for (const [i, [x, z]] of [[road(66) + 3.4, 66], [road(-16) - 4, -16]].entries()) hearth(on, i, x!, z!);
  on.set("winch", ...WINCH, { name: "winch", turn: -0.9 });
  s.add("bridge", { position: [BRIDGE.x, height(BRIDGE.x, BRIDGE.z + 8) + 0.05, BRIDGE.z + 7.2], rotation: Quat.fromEuler(RAISED, 0, 0) }).with(Body, { kind: "kinematic" })
    .add("planks", { mesh: props.bridge, material: looks.plain, position: [0, 0, -7] }).with(Collider, { size: [3.4, 0.14, 14], layer: "still" }).with(Ground);
  for (const [i, [x, z]] of STONES.entries()) { const it = on.set("standing", x, z, { name: `stone${i}`, turn: i ? -0.8 : 0.7, sink: 0.1 }); it.add("rune", { mesh: props.rune, material: looks.plain, position: [0, 2, 0.5], tint: [0.05, 0.05, 0.05, 1] }); }
  s.add("door", { mesh: props.gate, material: looks.plain, position: [DOOR[0], 0.35, -75.2], scale: [1.12, 1.1, 1] }).with(Collider, { shape: "box", layer: "still" }).with(Body, { kind: "kinematic" }).with(Block, { size: [4, 4, 0.6] });
  for (const side of [-1, 1]) s.add(`rune${side > 0 ? 1 : 0}`, { mesh: props.rune, material: looks.plain, position: [DOOR[0] + side * 2.25, 3.1, -74.5], tint: [0.05, 0.05, 0.05, 1], scale: 1.1 });
  for (const [i, [x, z]] of [[road(30) - 3, 34], [road(30) + 4, 28], [road(-44) + 2.6, -44], [-30, 27]].entries()) s.add(`crate${i}`, { mesh: props.crate, material: looks.plain, position: spot(height, x!, z!, 0.5), rotation: Quat.fromEuler(0, i * 0.7, 0) }).with(Collider, { shape: "box", density: 200 }).with(Body);
}, { place: false });

/** A fire to rest at, cold until somebody does. */
export function hearth(on: Stage, i: number, x: number, z: number, y?: number, turn = 0): void {
  const it = on.set("hearth", x, z, { name: `hearth${i}`, ...(y !== undefined && { y }), turn });
  it.add("coals", { mesh: props.coals, material: looks.plain, tint: [0.03, 0.03, 0.03, 1] });
}
const start = spot(height, road(74), 74, 0.05);
const guard = (kind: "husk" | "slinger" | "brute", x: number, z: number, group: string, turn = 0) => ({ kind, at: spot(height, x, z, 0.05), group, turn });
export const vale: Place = {
  name: "vale", scene, start, facing: Math.PI, floor: -8, hearths: [spot(height, road(66) + 1.6, 66), spot(height, road(-16) - 2.2, -16)],
  spots: [guard("husk", road(32) + 1, 32, "camp"), guard("husk", road(27) - 3, 27, "camp", 0.6), guard("husk", WINCH[0] + 4, WINCH[1] - 1, "hill", 1.4), guard("slinger", WINCH[0] - 1, WINCH[1] - 5, "hill", 1.2),
    guard("husk", STONES[0][0] + 4, STONES[0][1] + 3, "west", 0.8), guard("husk", STONES[0][0] - 3, STONES[0][1] + 4, "west", 0.5), guard("slinger", STONES[0][0] + 1, STONES[0][1] - 4, "west", 0.4),
    guard("brute", STONES[1][0] - 3, STONES[1][1] + 3, "east", -0.8), guard("husk", road(-46), -46, "road"), guard("slinger", road(-52) + 4, -52, "road", -0.3), guard("husk", road(-50) - 4, -50, "road", 0.3)],
};
