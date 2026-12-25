/** Skeletons, weights and clips made by code, for gen.mesh, gen.rig and createMesh. */
import { Quat, Vec3, type ClipDesc, type JointDesc, type ReadonlyVec3, type ReadonlyVec4, type TrackDesc } from "@haniya/engine";

const parentsOf = (joints: readonly JointDesc[]): number[] =>
  joints.map(({ parent }, i) => {
    if (parent === undefined || parent === null) return -1;
    const at = typeof parent === "number" ? parent : joints.findIndex((j) => j.name === parent);
    if (at < 0 || at >= i) throw new RangeError(`${joints[i]!.name}: its parent ${parent} must be a joint before it`);
    return at;
  });

/** Where joints are at rest: in the model, not in their parents. */
export function placesOf(joints: readonly JointDesc[]): Vec3[] {
  const parents = parentsOf(joints), places: Vec3[] = [], turns: Quat[] = [], sizes: Vec3[] = [];
  joints.forEach((j, i) => {
    const up = parents[i]!, at = j.position ?? [0, 0, 0], turn = j.rotation ?? [0, 0, 0, 1], size = j.scale ?? [1, 1, 1];
    places.push(up < 0 ? [...at] as Vec3 : Vec3.add(places[up]!, Quat.rotate(turns[up]!, Vec3.mul(at, sizes[up]!))));
    turns.push(up < 0 ? [...turn] as Quat : Quat.multiply(turns[up]!, turn)), sizes.push(up < 0 ? [...size] as Vec3 : Vec3.mul(sizes[up]!, size));
  });
  return places;
}

/** Weights for a mesh that fits a skeleton at rest: every vertex follows the bones it is close to. `soft` is how far from a joint, as a part
 *  of the bone, the next bone still has a say. Joints that nothing hangs on are the ends of bones; give the last ones of a hand or head `tips`. */
export function weightsFor(positions: ArrayLike<number>, joints: readonly JointDesc[], options: { soft?: number; tips?: Readonly<Record<string, ReadonlyVec3>>; ignore?: readonly string[] } = {}):
  { joints: Uint16Array; weights: Float32Array } {
  const places = placesOf(joints), parents = parentsOf(joints), power = 2 / Math.max(options.soft ?? 0.35, 0.05);
  const bones: { joint: number; from: ReadonlyVec3; way: Vec3; square: number }[] = [];
  const add = (joint: number, to: ReadonlyVec3): void => {
    const way = Vec3.sub(to, places[joint]!);
    bones.push({ joint, from: places[joint]!, way, square: Vec3.dot(way, way) });
  };
  joints.forEach((j, i) => {
    if (options.ignore?.includes(j.name)) return;
    const below = parents.flatMap((up, k) => (up === i ? [k] : []));
    for (const k of below) add(i, places[k]!);
    const tip = options.tips?.[j.name];
    if (tip) add(i, Vec3.add(places[i]!, tip));
    else if (!below.length) add(i, places[i]!);
  });
  if (!bones.length) throw new RangeError("a skeleton needs at least one joint");
  const count = positions.length / 3, own = new Uint16Array(count * 4), weights = new Float32Array(count * 4);
  const best = new Float64Array(joints.length);
  for (let v = 0; v < count; ++v) {
    best.fill(Infinity);
    const x = positions[v * 3]!, y = positions[v * 3 + 1]!, z = positions[v * 3 + 2]!;
    for (const { joint, from, way, square } of bones) {
      const px = x - from[0], py = y - from[1], pz = z - from[2];
      const t = square > 0 ? Math.min(1, Math.max(0, (px * way[0] + py * way[1] + pz * way[2]) / square)) : 0;
      const dx = px - way[0] * t, dy = py - way[1] * t, dz = pz - way[2] * t;
      best[joint] = Math.min(best[joint]!, Math.sqrt(dx * dx + dy * dy + dz * dz));
    }
    const near = [...best.keys()].filter((j) => best[j]! < Infinity).sort((a, b) => best[a]! - best[b]! || a - b).slice(0, 4), least = Math.max(best[near[0]!]!, 1e-5);
    near.forEach((j, k) => {
      const share = Math.pow(least / Math.max(best[j]!, 1e-5), power);
      own[v * 4 + k] = j, weights[v * 4 + k] = share < 0.02 ? 0 : share;
    });
    const sum = weights[v * 4]! + weights[v * 4 + 1]! + weights[v * 4 + 2]! + weights[v * 4 + 3]!;
    for (let k = 0; k < 4; ++k) weights[v * 4 + k]! /= sum;
  }
  return { joints: own, weights };
}

/** What a joint does at one moment; what is left out stays at rest. `turn` is added to its rotation at rest. */
export interface JointPose { position?: ReadonlyVec3; rotation?: ReadonlyVec4; turn?: ReadonlyVec4; scale?: ReadonlyVec3; }
/** A clip from a function of time: what the joints and shapes do at every moment. The last moment of a clip that repeats is the first again.
 *  clipFrom("Nod", 1, joints, (t) => ({ Head: { turn: Quat.fromEuler(0.3 * Math.sin(t * 2 * Math.PI), 0, 0) } })) */
export function clipFrom(name: string, seconds: number, joints: readonly JointDesc[], pose: (time: number) => Readonly<Record<string, JointPose | number>>, options: { rate?: number } = {}): ClipDesc {
  const steps = Math.max(1, Math.round(seconds * (options.rate ?? 30))), times = Float32Array.from({ length: steps + 1 }, (_, i) => (i / steps) * seconds);
  const tracks = new Map<string, { joint?: string; morph?: string; property?: "position" | "rotation" | "scale"; width: number; rest: readonly number[]; values: Float32Array }>();
  times.forEach((time, i) => {
    for (const [called, what] of Object.entries(pose(time))) {
      const put = (property: "position" | "rotation" | "scale" | undefined, rest: readonly number[], value: readonly number[]): void => {
        const key = `${called}/${property}`;
        let track = tracks.get(key);
        if (!track) {
          track = { ...(property ? { joint: called, property } : { morph: called }), width: rest.length, rest, values: new Float32Array((steps + 1) * rest.length) };
          for (let k = 0; k <= steps; ++k) track.values.set(rest, k * rest.length);
          tracks.set(key, track);
        }
        track.values.set(value, i * track.width);
      };
      if (typeof what === "number") {
        put(undefined, [0], [what]);
        continue;
      }
      const joint = joints.find((j) => j.name === called);
      if (!joint) throw new RangeError(`${name}: there is no joint ${called}`);
      const turn = joint.rotation ?? [0, 0, 0, 1];
      if (what.position) put("position", joint.position ?? [0, 0, 0], what.position);
      if (what.rotation ?? what.turn) put("rotation", turn, Quat.normalize(what.rotation ?? Quat.multiply(turn, what.turn!)));
      if (what.scale) put("scale", joint.scale ?? [1, 1, 1], what.scale);
    }
  });
  return { name, seconds, tracks: [...tracks.values()].map(({ joint, morph, property, values }) => ({ ...(morph === undefined ? { joint, property } : { morph }), times, values }) as TrackDesc) };
}
