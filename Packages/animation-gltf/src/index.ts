/** Skeletal animation. README.md beside this package shows how to use it. */
import { Bone, Mat4, Pose, Quat, Transform, Vec3, defineEvent, definePackage, entity, ext, f32, str, type ContentNode, type EntityId, type ReadonlyVec3, type ReadonlyVec4, type SavedPointer, type StepContext, type TransformData } from "@haniya/engine";
import { Animator } from "./components";

export { Animator, Drives } from "./components";
export { clipFrom, placesOf, weightsFor, type JointPose } from "./make";

/** A clip that does not repeat came to its end. */
export const Ended = defineEvent("animation.Ended", { entity: entity(), clip: str(), layer: f32() });
/** A clip came by a moment that anim.marks named. */
export const Mark = defineEvent("animation.Mark", { entity: entity(), clip: str(), name: str(), layer: f32(), weight: f32() });

export interface AddOptions {
  /** The clip that plays from the start. */ play?: string;
  /** Further models whose clips it can play, by key; those of another skeleton are brought onto this one. */ clips?: readonly (string | ContentNode)[];
  /** Which joints of those do what joints of this model do, where the names do not say it: { Bip_Thigh: "UpperLeg.L" }. */ joints?: Readonly<Record<string, string>>;
  /** The joint whose way over the ground anim.motion tells: "Root" or "Hips". */ motion?: string;
  /** Its turns as well. */ turns?: boolean;
  speed?: number;
}
export interface PlayOptions {
  /** Higher ones cover lower ones; 0 is the body. */ layer?: number;
  /** Seconds from what plays now to this. */ fade?: number;
  speed?: number;
  loop?: boolean;
  /** A layer above 0 lets go of the body at the end of a clip that does not repeat; true keeps its last moment. */ hold?: boolean;
  /** Seconds into the clip to go to. */ time?: number;
  /** From the start again, also when it is playing. */ restart?: boolean;
}
export interface LayerOptions {
  weight?: number;
  /** The joints it moves, with all that hangs on them: ["Spine"], or how much of each: { Spine: 0.5, Head: 1 }. */ joints?: readonly string[] | Readonly<Record<string, number>>;
  /** Adds what its clips do to what is below, counted from the rest pose or from the first moment of the clip that is named. */ additive?: boolean | string;
}
export interface ReachOptions {
  weight?: number;
  /** Of the last joint, in the world; without it, it keeps the one of the clips. */ rotation?: ReadonlyVec4;
  /** A place in the world that the elbow or knee points to. */ pole?: ReadonlyVec3;
}
export interface FeetOptions {
  feet: readonly string[];
  hips: string;
  /** What is below a foot; rays through the picture's meshes by default. Give one of the physics where there is one. */
  ground?: (from: ReadonlyVec3, distance: number) => { point: ReadonlyVec3; normal: ReadonlyVec3 } | null;
  /** How far up and down feet look for ground. */ reach?: number;
  weight?: number;
  /** How quickly they follow it. */ speed?: number;
}
export interface PlayingState { layer: number; clip: string; time: number; seconds: number; weight: number; speed: number; loop: boolean; ended: boolean; }
export interface AnimationState { model: string; playing: PlayingState[]; clips: string[]; joints: string[]; shapes: Record<string, number>; feet: number; }
export interface JointPlace { position: Vec3; rotation: Quat; scale: Vec3; }

const keyOf = (model: string | ContentNode): string => (typeof model === "string" ? model : model.key);
const list = (names: readonly string[]): string => names.join("\n");
const none = new Float32Array(0);

function start(e: EntityId, clips: string, shares: Float32Array, o: PlayOptions): void {
  const layer = o.layer ?? 0, fade = o.fade ?? 0.2, loop = o.loop ?? true;
  ext.anim_play(e, layer, clips, shares, Float32Array.of(fade, o.speed ?? 1, loop ? 1 : 0, layer === 0 || loop || o.hold ? -1 : fade, o.time ?? -1, o.restart ? 1 : 0));
}

export const anim = {
  /** Lets an entity with this model play clips. For a spawned model it is the root: anim.add(ctx, ctx.spawnModel(hero).root, hero, { play: "Idle" }). */
  add(ctx: StepContext, e: EntityId, model: string | ContentNode, options: AddOptions = {}): void {
    ctx.add(e, Pose, {});
    ctx.add(e, Animator, {
      model: keyOf(model), sources: list((options.clips ?? []).map(keyOf)), names: Object.entries(options.joints ?? {}).map(([theirs, ours]) => `${theirs}=${ours}`).join("\n"),
      motion: options.motion ?? "", turns: options.turns ?? false, start: options.play ?? "", speed: options.speed ?? 1,
    });
  },
  /** Plays a clip, fading from what the layer plays now. What plays already goes on, so that this can be said in every step. */
  play: (e: EntityId, clip: string, options: PlayOptions = {}): void => start(e, clip, Float32Array.of(1), options),
  /** Clips in step with each other, each by its share: anim.blend(e, { Walk: 1 - t, Run: t }). New shares take effect at once. */
  blend(e: EntityId, shares: Readonly<Record<string, number>>, options: PlayOptions = {}): void {
    const names = Object.keys(shares);
    if (!names.length) throw new RangeError("anim.blend needs at least one clip");
    start(e, list(names), Float32Array.from(names, (n) => Math.max(0, shares[n]!)), options);
  },
  /** A layer lets go; the first one goes back to rest. */
  stop: (e: EntityId, options: { layer?: number; fade?: number } = {}): void => ext.anim_stop(e, options.layer ?? 0, options.fade ?? 0.2),
  /** How a layer covers those below: which joints, how much, or as an addition. */
  layer(e: EntityId, layer: number, { weight = 1, joints = [], additive = false }: LayerOptions): void {
    const all: (readonly [string, number])[] = Array.isArray(joints) ? (joints as readonly string[]).map((n) => [n, 1] as const) : Object.entries(joints as Readonly<Record<string, number>>);
    ext.anim_layer(e, layer, Float32Array.of(weight, additive ? 1 : 0), typeof additive === "string" ? additive : "", list(all.map(([n]) => n)), Float32Array.from(all, ([, w]) => w));
  },
  /** How much of shapes is there, whatever the clips say; null lets them decide again. */
  shapes(e: EntityId, values: Readonly<Record<string, number | null>>): void {
    const names = Object.keys(values);
    ext.anim_shapes(e, list(names), Float32Array.from(names, (n) => values[n] ?? NaN));
  },
  /** Names moments of a clip in seconds, for Mark events: anim.marks("Walk", { left: 0.1, right: 0.6 }). Of one model only, if it is given. */
  marks(clip: string, moments: Readonly<Record<string, number | readonly number[]>>, model?: string | ContentNode): void {
    const all = Object.entries(moments).flatMap(([name, at]) => (typeof at === "number" ? [at] : at).map((t) => [name, t] as const));
    ext.anim_marks(model ? `${keyOf(model)}\n${clip}` : clip, list(all.map(([n]) => n)), Float32Array.from(all, ([, t]) => t));
  },

  /** How far the clips carry the character in this step, in the world: give it to the physics as a velocity, or to anim.walk. Nothing before its first pose. */
  motion(ctx: StepContext, e: EntityId): { move: Vec3; turn: Quat } {
    if (!anim.ready(e)) return { move: [0, 0, 0], turn: [0, 0, 0, 1] };
    const n = ext.anim_motion(e, ctx.dt), { rotation, scale } = Mat4.decompose(ctx.worldMatrix(e));
    return { move: Quat.rotate(rotation, Vec3.mul([n[0]!, n[1]!, n[2]!], scale)), turn: [n[3]!, n[4]!, n[5]!, n[6]!] };
  },
  /** Moves the entity by its clips, where nothing else does. */
  walk(ctx: StepContext, e: EntityId): void {
    const { move, turn } = anim.motion(ctx, e), t = ctx.get(e, Transform)!;
    ctx.setTransform(e, { position: Vec3.add(t.position, move), rotation: Quat.normalize(Quat.multiply(t.rotation, turn)) });
  },
  /** Whether it had its first pose, after which it can be asked. */
  ready: (e: EntityId): boolean => ext.anim_ready(e),
  /** Where a joint is in the world: in the pose that is shown, or with `next` in the one that the clips will give at the end of this step. */
  joint(ctx: StepContext, e: EntityId, name: string, options: { next?: boolean } = {}): JointPlace {
    const n = ext.anim_joints(e, name, options.next ? ctx.dt : -1), m = ctx.worldMatrix(e), at = Mat4.decompose(m);
    return {
      position: Mat4.transformPoint(m, [n[0]!, n[1]!, n[2]!]),
      rotation: Quat.multiply(at.rotation, [n[3]!, n[4]!, n[5]!, n[6]!]), scale: Vec3.mul(at.scale, [n[7]!, n[8]!, n[9]!]),
    };
  },

  // What follows is for one step, after the clips and in the order it was said: say it again in every step.
  /** Bends an arm or a leg so that its last joint comes to a place: anim.reach(e, "Hand.R", handle). With three joints, those are bent. */
  reach(e: EntityId, joint: string | readonly [string, string, string], target: ReadonlyVec3, { weight = 1, rotation, pole }: ReachOptions = {}): void {
    ext.anim_goal(e, 0, typeof joint === "string" ? joint : list(joint), Float32Array.of(...target, weight, rotation ? 1 : 0, ...(rotation ?? [0, 0, 0, 1]), pole ? 1 : 0, ...(pole ?? [0, 0, 0])));
  },
  /** Turns the last of the joints to look at a place, each doing its part: anim.look(e, ["Neck", "Head"], player). `limit` is an angle in radians;
      `forward` is where it looks at rest in the model, +z in files that keep to glTF. */
  look(e: EntityId, joints: string | readonly string[], target: ReadonlyVec3, { weight = 1, limit = 1.2, forward = [0, 0, 1] }: { weight?: number; limit?: number; forward?: ReadonlyVec3 } = {}): void {
    ext.anim_goal(e, 1, typeof joints === "string" ? joints : list(joints), Float32Array.of(...target, weight, ...forward, Math.cos(limit)));
  },
  /** Moves a joint and all that hangs on it, in the world. */
  shift: (e: EntityId, joint: string, way: ReadonlyVec3): void => ext.anim_goal(e, 2, joint, Float32Array.of(...way)),
  /** Turns a joint and all that hangs on it: as the joint sees it, or in the world. */
  turn: (e: EntityId, joint: string, by: ReadonlyVec4, { weight = 1, world = false }: { weight?: number; world?: boolean } = {}): void => ext.anim_goal(e, 3, joint, Float32Array.of(...by, weight, world ? 1 : 0)),
  /** Puts a joint somewhere in its parent, whatever the clips say. */
  put(e: EntityId, joint: string, { position, rotation, scale }: TransformData, weight = 1): void {
    ext.anim_goal(e, 4, joint, Float32Array.of((position ? 1 : 0) + (rotation ? 2 : 0) + (scale ? 4 : 0), ...(position ?? [0, 0, 0]), ...(rotation ?? [0, 0, 0, 1]), ...(scale ?? [1, 1, 1]), weight));
  },

  /** Puts the feet on uneven ground: legs bend, hips go down, soles lie flat. Say it in every step while the character stands on the ground, after what
      moves it; without it, or with weight 0, the feet let go of the ground. */
  feet(ctx: StepContext, e: EntityId, { feet, hips, ground, reach = 0.5, weight = 1, speed = 12 }: FeetOptions): void {
    if (!anim.ready(e)) return;
    const base = ctx.worldMatrix(e)[13], look = ground ?? ((origin: ReadonlyVec3, maxDistance: number) => ctx.raycast({ origin: [...origin] as Vec3, direction: [0, -1, 0] }, { maxDistance, ignore: e }));
    const found = feet.flatMap((name) => {
      const { position: [x, , z] } = anim.joint(ctx, e, name, { next: true }), hit = look([x, base + reach, z], reach * 2);
      return hit ? [hit.point[1] - base, ...hit.normal] : [0, 0, 1, 0];
    });
    ext.anim_feet(e, hips, list(feet), Float32Array.from(found), Float32Array.of(weight, speed));
  },
  /** Lets go of the ground, for a jump. */
  lift: (e: EntityId): void => ext.anim_feet(e, "", "", none, Float32Array.of(0, 12)),
  /** Hangs an entity on a joint, a sword in a hand, and returns the entity between them that moves with the joint. */
  attach(ctx: StepContext, thing: EntityId, to: EntityId, model: string | ContentNode, joint: string, place: TransformData = {}): EntityId {
    const at = ctx.model(model).joints.findIndex((j) => j.name === joint);
    if (at < 0) throw new RangeError(`${keyOf(model)} has no joint ${joint}`);
    const holder = ctx.spawn();
    ctx.add(holder, Transform, {}), ctx.add(holder, Bone, { joint: at }), ctx.setParent(holder, to);
    ctx.setParent(thing, holder), ctx.setTransform(thing, place);
    return holder;
  },
  /** What an entity plays, with times and weights, and what it could play. */
  state: (e: EntityId): AnimationState => JSON.parse(ext.anim_state(e)) as AnimationState,
};

definePackage("@haniya/animation-gltf", {
  /** { entity } tells all about one; { joints: true } with its pose as well: ten numbers for each joint, in the entity. */
  state(question?: { entity?: EntityId; joints?: boolean }) {
    const [animated, playing, milliseconds] = ext.anim_counts();
    if (question?.entity === undefined) return { animated, playing, milliseconds, entities: Array.from(ext.anim_entities(), (e) => ({ entity: e as EntityId, ...anim.state(e as EntityId) })).map(({ entity: e, model, playing: now }) => ({ entity: e, model, playing: now })) };
    const state = anim.state(question.entity), n = question.joints ? ext.anim_joints(question.entity, "", -1) : none;
    return { ...state, ...(question.joints && { pose: Object.fromEntries(state.joints.map((name, i) => [name, Array.from(n.subarray(i * 10, i * 10 + 10))])) }) };
  },
  capture(_ctx, keep) {
    const state = ext.anim_save();
    return { state, entities: Array.from(ext.anim_entities(), (e) => keep(e as EntityId)) };
  },
  restore(_ctx, kept: { state: string; entities: readonly SavedPointer[] }, find) {
    ext.anim_restore(kept.state, BigUint64Array.from(kept.entities, (e) => find(e) ?? 0n));
  },
});
