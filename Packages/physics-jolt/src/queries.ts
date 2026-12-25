import { ext, type EntityId, type ReadonlyVec3, type ReadonlyVec4 } from "@haniya/engine";
import { layerIndex, layerCount } from "./settings";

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
  /** The Body, Character, Soft or lone Collider, */
  entity: EntityId;
  /** and the Collider of it that was hit. */
  part: EntityId;
  distance: number;
  point: [number, number, number];
  /** Of the surface. */
  normal: [number, number, number];
}
export type Shape =
  | { box: ReadonlyVec3; turn?: ReadonlyVec4 }
  | { sphere: number }
  /** Radius and whole height. */
  | { capsule: readonly [number, number]; turn?: ReadonlyVec4 }
  | { cylinder: readonly [number, number]; turn?: ReadonlyVec4 };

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
  const entities = ext.physics_hits(), out: Hit[] = [];
  for (let i = 0; i < numbers.length / 8; ++i) {
    const n = numbers.subarray(i * 8, i * 8 + 8);
    out.push({ entity: entities[i * 2] as EntityId, part: entities[i * 2 + 1] as EntityId, distance: n[1]!, point: [n[2]!, n[3]!, n[4]!], normal: [n[5]!, n[6]!, n[7]!] });
  }
  return out;
}
function ray(from: ReadonlyVec3, direction: ReadonlyVec3, distance: number): number[] {
  const length = Math.hypot(...direction);
  if (!(length > 0)) throw new RangeError("the direction of a ray is [0, 0, 0]");
  return [...from, direction[0] / length, direction[1] / length, direction[2] / length, distance];
}
function told(shape: Shape): [kind: string, size: ReadonlyVec3, turn: ReadonlyVec4] {
  const turn = ("turn" in shape && shape.turn) || [0, 0, 0, 1] as const;
  if ("box" in shape) return ["box", shape.box, turn];
  if ("sphere" in shape) return ["sphere", [shape.sphere * 2, shape.sphere * 2, shape.sphere * 2], turn];
  const [kind, [radius, height]] = "capsule" in shape ? ["capsule", shape.capsule] as const : ["cylinder", shape.cylinder] as const;
  return [kind, [radius * 2, height, radius * 2], turn];
}

/** The first thing on the way, or null. Things that came in this step are not there before the next one. */
export const raycast = (from: ReadonlyVec3, direction: ReadonlyVec3, distance = 1000, ask?: Ask): Hit | null =>
  rows(ext.physics_cast(Float32Array.from(ray(from, direction, distance)), layersOf(ask), exceptOf(ask), flagsOf(ask, false)))[0] ?? null;
/** Everything on the way, nearest first. */
export const raycastAll = (from: ReadonlyVec3, direction: ReadonlyVec3, distance = 1000, ask?: Ask): Hit[] =>
  rows(ext.physics_cast(Float32Array.from(ray(from, direction, distance)), layersOf(ask), exceptOf(ask), flagsOf(ask, true)));
/** Many rays at once, much faster than one after the other: seven numbers each, from, direction of length 1 and distance. Gives the first hit of each, or null. */
export function raycasts(rays: Float32Array, ask?: Ask): (Hit | null)[] {
  const numbers = ext.physics_cast(rays, layersOf(ask), exceptOf(ask), flagsOf(ask, false)), out: (Hit | null)[] = new Array(Math.floor(rays.length / 7)).fill(null);
  rows(numbers).forEach((hit, i) => { out[numbers[i * 8]!] = hit; });
  return out;
}
const moving = (shape: Shape, at: ReadonlyVec3, direction: ReadonlyVec3, distance: number, ask: Ask | undefined, all: boolean): Hit[] => {
  const [kind, size, turn] = told(shape), [, , , x, y, z] = ray(at, direction, distance);
  return rows(ext.physics_sweep(kind, Float32Array.of(...size, ...at, ...turn, x!, y!, z!, distance), layersOf(ask), exceptOf(ask), flagsOf(ask, all)));
};
/** What a shape meets first when it moves; a distance below 0 is how deep it is in something from the start. */
export const sweep = (shape: Shape, at: ReadonlyVec3, direction: ReadonlyVec3, distance: number, ask?: Ask): Hit | null => moving(shape, at, direction, distance, ask, false)[0] ?? null;
export const sweepAll = (shape: Shape, at: ReadonlyVec3, direction: ReadonlyVec3, distance: number, ask?: Ask): Hit[] => moving(shape, at, direction, distance, ask, true);
/** What is inside a shape, deepest first; `distance` is how deep. */
export function overlap(shape: Shape, at: ReadonlyVec3, ask?: Ask): Hit[] {
  const [kind, size, turn] = told(shape);
  return rows(ext.physics_overlap(kind, Float32Array.of(...size, ...at, ...turn), layersOf(ask), exceptOf(ask), flagsOf(ask, true)));
}
/** What touches an entity now, or is closer than 3 centimetres; `distance` is how deep they are in each other. */
export const contacts = (entity: EntityId): Hit[] => rows(ext.physics_contacts(entity, 0));
/** Bodies that are deeper in something solid than this, which a settled scene has none of: what rests on something is up to 0.02 in it. */
export function penetrations(deeper = 0.03): (Hit & { body: EntityId })[] {
  const numbers = ext.physics_contacts(null, deeper), found = rows(numbers), bodies = found.length ? ext.physics_askers() : none;
  return found.map((hit, i) => ({ body: bodies[numbers[i * 8]!] as EntityId, ...hit }));
}
