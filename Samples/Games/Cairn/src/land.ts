// Ground from a function of x and z, and putting things on it.
import { defineAsset, gen, geometry, Quat, type ContentNode, type Mesh, type StaticObject, type Vec3 } from "@haniya/engine";
import { Collider } from "@haniya/physics-jolt";
import { Block, Ground } from "@haniya/navigation-recast";
import { looks } from "./looks";
import { HARD, meadow, props, type Prop } from "./props";
import { hash, type Rgb } from "./shapes";

export type Height = (x: number, z: number) => number;
export type Look = keyof typeof looks;
/** Someone who waits somewhere. Those of a group wake together. */
export interface Spot { kind: "husk" | "slinger" | "brute" | "warden"; at: readonly [number, number, number]; turn?: number; group?: string; /** How near one comes before it wakes. */ wake?: number }
export interface Place { name: "vale" | "barrow" | "summit"; scene: ContentNode; start: Vec3; facing: number; spots: Spot[]; /** Fires to rest at: where, and where one stands. */ hearths: Vec3[]; /** Below this one has fallen. */ floor: number }

export function groundMesh(half: number, cells: number, height: Height, color: (x: number, y: number, z: number, steep: number) => Rgb): Mesh {
  const n = cells + 1, size = (half * 2) / cells, positions = new Float32Array(n * n * 3), colors = new Float32Array(n * n * 4), indices = new Uint32Array(cells * cells * 6), at = (i: number) => i * size - half;
  for (let j = 0, v = 0; j < n; j++) for (let i = 0; i < n; i++, v++) positions.set([at(i), height(at(i), at(j)), at(j)], v * 3);
  for (let j = 0, v = 0; j < n; j++) for (let i = 0; i < n; i++, v++) {
    const y = (a: number, b: number) => positions[(Math.min(cells, Math.max(0, b)) * n + Math.min(cells, Math.max(0, a))) * 3 + 1]!;
    colors.set([...color(at(i), y(i, j), at(j), Math.hypot(y(i + 1, j) - y(i - 1, j), y(i, j + 1) - y(i, j - 1)) / (2 * size)), 1], v * 4);
  }
  // Each square is cut along the way that bends less.
  for (let j = 0, k = 0; j < cells; j++) for (let i = 0; i < cells; i++, k += 6) {
    const a = j * n + i, b = a + 1, c = a + n, d = c + 1, y = (v: number) => positions[v * 3 + 1]!;
    indices.set(Math.abs(y(a) - y(d)) < Math.abs(y(b) - y(c)) ? [a, d, b, a, c, d] : [a, c, b, b, c, d], k);
  }
  return geometry.normals({ positions, colors, indices });
}

export interface Set { /** Turn around y. */ turn?: number; tilt?: readonly [number, number]; scale?: number | Vec3; /** How deep in the ground. */ sink?: number; look?: Look; y?: number; /** Nothing bumps into it. */ soft?: boolean; name?: string }
/** The camera stays in front of these; what else stands about gives way to it, see veil in clay.slang. */
const WALLS: ReadonlySet<Prop> = new Set(["wall", "broken", "cliff", "arch"]);
/** Puts props where the ground is. */
export class Stage {
  constructor(readonly root: StaticObject, readonly height: Height, readonly look: Look) {}
  set(prop: Prop, x: number, z: number, o: Set = {}): StaticObject {
    const { scale = 1, turn = 0, tilt = [0, 0], sink = 0 } = o, size = typeof scale === "number" ? scale : Math.max(scale[0], scale[2]);
    const it = this.root.add(o.name ?? prop, { mesh: props[prop], material: looks[o.look ?? this.look], position: [x, (o.y ?? this.height(x, z)) - sink, z], rotation: Quat.fromEuler(tilt[0], turn, tilt[1]), scale });
    if (o.soft) return it;
    if (prop.startsWith("tree") || prop.startsWith("pine")) it.with(Collider, { shape: "cylinder", size: [0.6, 5, 0.6], center: [0, 2, 0], layer: "prop" }).with(Block, { kind: "cylinder", size: [0.7 * size, 3, 0.7 * size] });
    else if (HARD[prop]) it.with(Collider, { shape: HARD[prop]!, layer: WALLS.has(prop) ? "still" : "prop" }).with(Ground, { solid: true });
    return it;
  }
}
/** The ground itself, with grass on it where `grows` says so, in pieces that are drawn when they are seen. */
export function addGround(root: StaticObject, name: string, o: { half: number; cells: number; height: Height; color: (x: number, y: number, z: number, steep: number) => Rgb; grass?: { grows: (x: number, z: number) => number; colors: readonly Rgb[]; per: number; tall?: number } }): void {
  const model = defineAsset(`${name}.ground`, () => gen.mesh(groundMesh(o.half, o.cells, o.height, o.color)));
  root.add("ground", { mesh: model, material: looks.ground, castShadows: true }).with(Collider, { shape: "mesh", layer: "still", friction: 0.8 }).with(Ground);
  const { grass } = o;
  if (!grass) return;
  const piece = 20, group = root.add("grass"), count = Math.ceil((o.half * 2) / piece);
  for (let j = 0; j < count; j++) for (let i = 0; i < count; i++) {
    const places: [number, number, number][] = [], x0 = i * piece - o.half, z0 = j * piece - o.half;
    for (let k = 0; k < grass.per; k++) {
      const x = x0 + hash(k, i * 131 + j, 1) * piece, z = z0 + hash(k, i * 131 + j, 2) * piece;
      if (hash(k, i * 131 + j, 3) < grass.grows(x, z)) places.push([x - x0, o.height(x, z), z - z0]);
    }
    if (places.length < 20) continue;
    group.add(`${i}.${j}`, { mesh: defineAsset(`${name}.grass.${i}.${j}`, () => gen.mesh(meadow(places, i * 71 + j, grass.colors, grass.tall))), material: looks.grass, position: [x0, 0, z0], castShadows: false });
  }
}
/** The place of an object of the scene that a script brings to life. */
export const spot = (height: Height, x: number, z: number, y = 0): Vec3 => [x, height(x, z) + y, z];
