// The barrow: a passage with blades, a hall that shuts behind those who enter, and stones that fall when stepped on.
import { defineScene, gen, Quat, type Vec3 } from "@haniya/engine";
import { Body, Collider } from "@haniya/physics-jolt";
import { Block, Ground } from "@haniya/navigation-recast";
import { Stage, type Place } from "./land";
import { looks } from "./looks";
import { props } from "./props";
import { hash } from "./shapes";
import { hearth } from "./vale";

/** Rises between the hall and the pit. */
export const level = (_: number, z: number): number => 3 * Math.min(1, Math.max(0, (-57 - z) / 12));
const FLOOR = looks.floor, BLACK = looks.dark;

export const BLADES = [-17, -23, -29], STEPS = Array.from({ length: 7 }, (_, i) => [((i * 5) % 3 - 1) * 1.5, -73.4 - i * 2.45] as const);
export const TORCH = 2.6;
const EAST = Math.PI / 2, WEST = -EAST;
/** Where torches hang: x, y, z, where to, and how bright. The game puts flames there. */
export const TORCHES: readonly (readonly [number, number, number, number, number])[] = [
  [-3.5, 2.6, -4, EAST, 1], [3.5, 2.6, -10, WEST, 1], [-2.1, 2.6, -14, EAST, 0.8], [2.1, 2.6, -20, WEST, 0.8], [-2.1, 2.6, -26, EAST, 0.8], [2.1, 2.6, -32, WEST, 0.8],
  ...[-38.5, -45, -51.5].flatMap((z) => [[-5.45, 3, z, EAST, 1.2], [5.45, 3, z, WEST, 1.2]] as const), [15.5, 2.4, -41.5, Math.PI, 1],
  [-2.1, 3.6, -59, EAST, 0.9], [2.1, 5.4, -66, WEST, 0.9], [-8.5, 5.6, -78, EAST, 1.3], [8.5, 5.6, -84, WEST, 1.3], [-3, 5.6, -92.5, 0, 1], [3, 5.6, -92.5, 0, 1],
];
export const HALL = { from: -34, to: -56, half: 12 };

const scene = defineScene("barrow", (s) => {
  const on = new Stage(s, level, "tomb"), walls = s.add("walls"), floors = s.add("floors");
  let n = 0;
  /** A wall between two corners. */
  const wall = (ax: number, az: number, bx: number, bz: number, y = 0, high = 5) => {
    const long = Math.hypot(bx - ax, bz - az), short = long < 4.5, pieces = Math.max(1, Math.round(long / (short ? 1.9 : 6))), rows = Math.max(1, Math.round(high / 3.4)), turn = Math.atan2(-(bz - az), bx - ax);
    for (let i = 0; i < pieces; i++) for (let r = 0; r < rows; r++) { const t = (i + 0.5) / pieces; walls.add("wall", { mesh: short ? props.pier : props.wall, material: looks.tomb, position: [ax + (bx - ax) * t, y + r * high / rows, az + (bz - az) * t], rotation: Quat.fromEuler(0, turn + (hash(n++) > 0.5 ? Math.PI : 0), 0), scale: [long / pieces / (short ? 1.87 : 5.9), high / rows / 3.36, 1] }); }
    // What is dark behind the joints is also what one bumps into.
    walls.add("core", { mesh: gen.box({ width: long, height: high, depth: 0.5 }), material: BLACK, position: [(ax + bx) / 2, y + high / 2, (az + bz) / 2], rotation: Quat.fromEuler(0, turn, 0) }).with(Collider, { size: [long, high, 0.8], layer: "still" }).with(Ground, { solid: true });
  };
  const flat = (x0: number, x1: number, z0: number, z1: number, y = 0, high = 5) => {
    floors.add("floor", { mesh: gen.box({ width: x1 - x0, height: 1, depth: z0 - z1 }), material: FLOOR, position: [(x0 + x1) / 2, y - 0.5, (z0 + z1) / 2] }).with(Collider, { layer: "still", friction: 0.8 }).with(Ground);
    floors.add("roof", { mesh: gen.box({ width: x1 - x0 + 1.6, height: 0.6, depth: z0 - z1 + 1.6 }), material: BLACK, position: [(x0 + x1) / 2, y + high + 0.3, (z0 + z1) / 2] });
  };
  for (const [i, [x, y, z, turn, strong]] of TORCHES.entries()) s.add(`torch${i}`, { mesh: props.torch, material: looks.plain, position: [x, y, z], rotation: Quat.fromEuler(0, turn, 0), castShadows: false }).add("light", { position: [0, 0.35, 0.5], light: { kind: "point", color: [1, 0.55, 0.24], intensity: TORCH * strong, range: 12 } });

  // Where one comes in.
  flat(-4, 4, 0.5, -12); wall(-4, 0.5, -4, -12); wall(4, 0.5, 4, -12); wall(-4, 0.5, 4, 0.5); wall(-4, -12, -2.2, -12); wall(2.2, -12, 4, -12);
  hearth(on, 0, 2.2, -5);
  on.set("stump", -2.8, -9.6, { scale: 0.7 }); on.set("rock1", 3, -1, { scale: 0.6, sink: 0.2 });
  // The passage with the blades.
  flat(-2.6, 2.6, -12, -34); wall(-2.6, -12, -2.6, -34); wall(2.6, -12, 2.6, -34);
  for (const [i, z] of BLADES.entries()) s.add(`blade${i}`, { mesh: props.blade, material: looks.plain, position: [0, 4.7, z] });
  // The hall.
  flat(-HALL.half, HALL.half, HALL.from, HALL.to, 0, 9);
  wall(-12, -34, -2.2, -34, 0, 9); wall(2.2, -34, 12, -34, 0, 9); wall(-2.2, -34, 2.2, -34, 5, 4); wall(-12, -34, -12, -56, 0, 9); wall(12, -34, 12, -42, 0, 9); wall(12, -47, 12, -56, 0, 9); wall(12, -42, 12, -47, 4, 5); wall(-12, -56, -2.2, -56, 0, 9); wall(2.2, -56, 12, -56, 0, 9); wall(-2.2, -56, 2.2, -56, 5, 4);
  for (const x of [-6, 6]) for (const z of [-38.5, -45, -51.5]) { on.set("column", x, z, { scale: [1.1, 1.9, 1.1] }); }
  const fire = on.set("brazier", 0, -45, { scale: 1 }); fire.add("coals", { mesh: props.coals, material: looks.plain, position: [0, 1.7, 0], scale: [2.6, 1.6, 2.6], tint: [0.75, 0.42, 0.3, 1] }); fire.add("light", { position: [0, 2.8, 0], light: { kind: "point", color: [1, 0.5, 0.2], intensity: 4.5, range: 24 } });
  for (const [x, turn] of [[-11.5, Math.PI / 2], [11.5, -Math.PI / 2]] as const) for (const z of [-37.5, -52]) s.add("banner", { mesh: props.banner, material: looks.leaves, position: [x, 6.4, z], rotation: Quat.fromEuler(0, turn, 0), scale: 1.6 });
  for (const [x, z] of [[-9, -36.5], [-10, -54], [9.5, -37], [10, -53.5]] as const) on.set("rock2", x, z, { scale: 0.8, sink: 0.2 });
  s.add("bars0", { mesh: props.bars, material: looks.plain, position: [0, -4, -34], scale: [1.5, 1.35, 1] }).with(Collider, { shape: "box", layer: "still" }).with(Body, { kind: "kinematic" });
  s.add("bars1", { mesh: props.bars, material: looks.plain, position: [0, 0, -56], scale: [1.5, 1.35, 1] }).with(Collider, { shape: "box", layer: "still" }).with(Body, { kind: "kinematic" }).with(Block, { size: [3, 3.6, 0.5], center: [0, 1.75, 0] });
  // A side room with something worth the way.
  flat(12, 19, -41, -48, 0, 4); wall(12.4, -41, 19, -41, 0, 4); wall(12.4, -48, 19, -48, 0, 4); wall(19, -41, 19, -48, 0, 4);
  s.add("chest", { mesh: props.chest, material: looks.plain, position: [17.4, 0, -44.5], rotation: Quat.fromEuler(0, -Math.PI / 2, 0) }).with(Collider, { shape: "box", layer: "still" }).with(Ground, { solid: true }).add("lid", { mesh: props.lid, material: looks.plain, position: [0, 0.55, -0.35] });
  for (const [i, [x, z]] of [[14, -42.2], [13.4, -47], [14.3, -46.7], [-10.5, -44]].entries()) s.add(`crate${i}`, { mesh: props.crate, material: looks.plain, position: [x!, 0.5, z!], rotation: Quat.fromEuler(0, i, 0) }).with(Collider, { shape: "box", density: 200 }).with(Body);
  // Up to the pit.
  const slope = Math.hypot(12, 3);
  floors.add("ramp", { mesh: gen.box({ width: 5.2, height: 1, depth: slope + 0.6 }), material: FLOOR, position: [0, 1.02, -63], rotation: Quat.fromEuler(Math.atan2(3, 12), 0, 0) }).with(Collider, { layer: "still", friction: 0.8 }).with(Ground);
  floors.add("roof", { mesh: gen.box({ width: 6.8, height: 0.6, depth: 14 }), material: BLACK, position: [0, 8.1, -63] }); flat(-2.6, 2.6, -56, -57.4, 0, 8);
  wall(-2.6, -56, -2.6, -72, 0, 8); wall(2.6, -56, 2.6, -72, 0, 8);
  flat(-2.6, 2.6, -68.6, -72, 3, 6); hearth(on, 1, -1.7, -69.6, 3);
  const deep = -7; floors.add("bottom", { mesh: gen.box({ width: 18, height: 1, depth: 20 }), material: BLACK, position: [0, deep, -80.5] }).with(Collider, { layer: "still" }); floors.add("roof", { mesh: gen.box({ width: 19, height: 0.6, depth: 24 }), material: BLACK, position: [0, 11.3, -81.5] });
  wall(-9, -72, -9, -93, deep, 18); wall(9, -72, 9, -93, deep, 18); wall(-9, -72, -2.6, -72, deep, 18); wall(2.6, -72, 9, -72, deep, 18); wall(-2.6, -72, 2.6, -72, 8, 3); wall(-2.6, -72.2, 2.6, -72.2, deep, 9.4); wall(-9, -93, -2, -93, 3, 8); wall(2, -93, 9, -93, 3, 8); wall(-2, -93, 2, -93, 7.4, 3.6); wall(-9, -89.6, 9, -89.6, deep, 9.4);
  for (let i = 0; i < 16; i++) { const x = (hash(i, 3) - 0.5) * 15, z = -73.5 - hash(i, 4) * 14; s.add("spike", { mesh: props.rock0, material: looks.plain, position: [x, deep + 0.6, z], rotation: Quat.fromEuler(hash(i, 5) * 0.3, i, 0), scale: [0.5, 2.2 + hash(i, 6) * 2, 0.5] }); }
  for (const [i, [x, z]] of STEPS.entries()) s.add(`step${i}`, { mesh: gen.box({ width: 1.9, height: 0.7, depth: 1.9 }), material: FLOOR, position: [x, 2.65, z], tint: [1.7, 1.6, 1.5, 1] }).with(Collider, { layer: "still", density: 900 }).with(Body, { kind: "kinematic" });
  floors.add("ledge", { mesh: gen.box({ width: 18, height: 1, depth: 4 }), material: FLOOR, position: [0, 2.5, -91.2] }).with(Collider, { layer: "still" }).with(Ground);
 
  s.add("cold", { mesh: gen.box({ width: 4, height: 4.6, depth: 0.2 }), material: { baseColor: [0, 0, 0, 1], emissive: [0.55, 0.7, 1.1], roughness: 1 }, position: [0, 5.2, -94] }).add("light", { position: [0, 0, 1.6], light: { kind: "point", color: [0.6, 0.75, 1], intensity: 16, range: 14 } });
}, { place: false });

const at = (x: number, z: number): Vec3 => [x, level(x, z) + 0.05, z];
export const barrow: Place = {
  name: "barrow", scene, start: at(0, -2), facing: Math.PI, floor: -5, hearths: [at(1, -5), at(-0.3, -70)],
  spots: [{ kind: "husk", at: at(-4, -48), group: "hall", wake: 7 }, { kind: "husk", at: at(4.5, -49), group: "hall", wake: 7 }, { kind: "slinger", at: at(0, -53.5), group: "hall", wake: 7 }, { kind: "brute", at: at(8.5, -44), turn: -1.2, group: "hall", wake: 7 },
    { kind: "husk", at: at(-1, -60), group: "stairs", wake: 9 }, { kind: "slinger", at: [4.5, 3.05, -91], group: "ledge", wake: 17 }, { kind: "husk", at: [-3.5, 3.05, -91], group: "ledge", wake: 9 }],
};
