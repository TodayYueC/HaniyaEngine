import { ext, type EntityId, type ReadonlyVec2 } from "@haniya/engine";
import { layerCount, layerIndex } from "./settings";

export interface Ask {
  /** Only things in these layers. */
  layers?: readonly string[];
  /** Not these, for example the one that looks. */
  except?: EntityId | readonly EntityId[];
  /** Also Colliders that only notice. */
  sensors?: boolean;
  /** Only what has no Body. */
  still?: boolean;
}
export interface Hit {
  /** The Body or lone Collider, */
  entity: EntityId;
  /** and the Collider of it that was hit. */
  part: EntityId;
  distance: number;
  point: [number, number];
  /** Of the surface. */
  normal: [number, number];
}
export type Shape =
  | { box: ReadonlyVec2; turn?: number }
  | { circle: number }
  /** Width and height; the ends of the longer side are round. */
  | { capsule: ReadonlyVec2; turn?: number };

const none = new BigUint64Array(0), anyLayer = new Uint8Array(0);
function layersOf(ask?: Ask): Uint8Array {
  if (!ask?.layers) return anyLayer;
  const wanted = new Uint8Array(layerCount());
  for (const name of ask.layers) wanted[layerIndex(name)] = 1;
  return wanted;
}
const exceptOf = (ask?: Ask): BigUint64Array =>
  ask?.except === undefined ? none : typeof ask.except === "bigint" ? BigUint64Array.of(ask.except) : BigUint64Array.from(ask.except);
const flagsOf = (ask: Ask | undefined, all: boolean) => (ask?.sensors ? 1 : 0) | (all ? 2 : 0) | (ask?.still ? 4 : 0);

function rows(numbers: Float32Array): Hit[] {
  if (!numbers.length) return [];
  const entities = ext.physics2d_hits(), out: Hit[] = [];
  for (let i = 0; i < numbers.length / 6; ++i) {
    const n = numbers.subarray(i * 6, i * 6 + 6);
    out.push({ entity: entities[i * 2] as EntityId, part: entities[i * 2 + 1] as EntityId, distance: n[1]!, point: [n[2]!, n[3]!], normal: [n[4]!, n[5]!] });
  }
  return out;
}
function unit(direction: ReadonlyVec2): [number, number] {
  const length = Math.hypot(...direction);
  if (!(length > 0)) throw new RangeError("the direction of a ray is [0, 0]");
  return [direction[0] / length, direction[1] / length];
}
const told = (shape: Shape): [kind: string, size: ReadonlyVec2, turn: number] =>
  "circle" in shape ? ["circle", [shape.circle * 2, shape.circle * 2], 0] : "box" in shape ? ["box", shape.box, shape.turn ?? 0] : ["capsule", shape.capsule, shape.turn ?? 0];

/** The first thing on the way, or null. Things that came in this step are not there before the next one. */
export const raycast = (from: ReadonlyVec2, direction: ReadonlyVec2, distance = 1000, ask?: Ask): Hit | null =>
  rows(ext.physics2d_cast(Float32Array.of(...from, ...unit(direction), distance), layersOf(ask), exceptOf(ask), flagsOf(ask, false)))[0] ?? null;
/** Everything on the way, nearest first. */
export const raycastAll = (from: ReadonlyVec2, direction: ReadonlyVec2, distance = 1000, ask?: Ask): Hit[] =>
  rows(ext.physics2d_cast(Float32Array.of(...from, ...unit(direction), distance), layersOf(ask), exceptOf(ask), flagsOf(ask, true)));
/** Many rays at once, much faster than one after the other: five numbers each, from, direction of length 1 and distance. Gives the first hit of each, or null. */
export function raycasts(rays: Float32Array, ask?: Ask): (Hit | null)[] {
  const numbers = ext.physics2d_cast(rays, layersOf(ask), exceptOf(ask), flagsOf(ask, false)), out: (Hit | null)[] = new Array(Math.floor(rays.length / 5)).fill(null);
  rows(numbers).forEach((hit, i) => { out[numbers[i * 6]!] = hit; });
  return out;
}
const moving = (shape: Shape, at: ReadonlyVec2, direction: ReadonlyVec2, distance: number, ask: Ask | undefined, all: boolean): Hit[] => {
  const [kind, size, turn] = told(shape);
  return rows(ext.physics2d_sweep(kind, Float32Array.of(...size, turn, ...at, ...unit(direction), distance), layersOf(ask), exceptOf(ask), flagsOf(ask, all)));
};
/** What a shape meets first when it moves; the distance is 0 for what it is in from the start. */
export const sweep = (shape: Shape, at: ReadonlyVec2, direction: ReadonlyVec2, distance: number, ask?: Ask): Hit | null => moving(shape, at, direction, distance, ask, false)[0] ?? null;
export const sweepAll = (shape: Shape, at: ReadonlyVec2, direction: ReadonlyVec2, distance: number, ask?: Ask): Hit[] => moving(shape, at, direction, distance, ask, true);
/** What is inside a shape, deepest first; `distance` is about how deep. */
export function overlap(shape: Shape, at: ReadonlyVec2, ask?: Ask): Hit[] {
  const [kind, size, turn] = told(shape);
  return rows(ext.physics2d_overlap(kind, Float32Array.of(...size, turn, ...at), layersOf(ask), exceptOf(ask), flagsOf(ask, true)));
}
/** What touches an entity now; `distance` is how deep they are in each other, below 0 for a gap that is about to close. */
export const contacts = (entity: EntityId): Hit[] => rows(ext.physics2d_contacts(entity, 0));
/** Bodies that are deeper in something solid than this, which a settled scene has none of: what rests on something is up to half a centimetre in it. */
export function penetrations(deeper: number): (Hit & { body: EntityId })[] {
  const numbers = ext.physics2d_contacts(null, deeper), found = rows(numbers), bodies = found.length ? ext.physics2d_askers() : none;
  return found.map((hit, i) => ({ body: bodies[numbers[i * 6]!] as EntityId, ...hit }));
}

export interface Slid {
  /** Where the middle of the capsule is now. */
  position: [number, number];
  /** What it stands on, */
  ground: EntityId | null;
  /** and the direction of that ground. */
  normal: [number, number] | null;
  /** What else is in its way: walls and ceilings. */
  touches: EntityId[];
}
/** One step of a character: moves an upright capsule as far as it can go, along walls and slopes, and through platforms with oneWay when it goes up. The script
    keeps the speed and adds gravity: `slide([w, h], at, [vx * dt, vy * dt], { except: me })`. `slope` is the steepest ground to stand on, in radians. */
export function slide(size: ReadonlyVec2, at: ReadonlyVec2, way: ReadonlyVec2, ask?: Ask & { slope?: number }): Slid {
  const n = ext.physics2d_slide(Float32Array.of(...size, ...at, ...way), layersOf(ask), exceptOf(ask), flagsOf(ask, true), Math.cos(ask?.slope ?? 0.87));
  const all = ext.physics2d_hits(), grounded = n[2] === 1, touches: EntityId[] = [];
  for (let i = grounded ? 2 : 0; i < all.length; i += 2) if (!touches.includes(all[i] as EntityId)) touches.push(all[i] as EntityId);
  return { position: [n[0]!, n[1]!], ground: grounded ? all[0] as EntityId : null, normal: grounded ? [n[3]!, n[4]!] : null, touches };
}
