import { Bone, Mat4, Pose, Quat, Transform, Vec3, defineEvent, definePackage, entity, ext, f32, str } from "@haniya/engine";
import { Animator } from "./components";
import { Animator as Animator2, Drives } from "./components";
import { clipFrom, placesOf, weightsFor } from "./make";
const Ended = defineEvent("animation.Ended", { entity: entity(), clip: str(), layer: f32() });
const Mark = defineEvent("animation.Mark", { entity: entity(), clip: str(), name: str(), layer: f32(), weight: f32() });
const keyOf = (model) => typeof model === "string" ? model : model.key;
const list = (names) => names.join("\n");
const none = new Float32Array(0);
function start(e, clips, shares, o) {
  const layer = o.layer ?? 0, fade = o.fade ?? 0.2, loop = o.loop ?? true;
  ext.anim_play(e, layer, clips, shares, Float32Array.of(fade, o.speed ?? 1, loop ? 1 : 0, layer === 0 || loop || o.hold ? -1 : fade, o.time ?? -1, o.restart ? 1 : 0));
}
const anim = {
  /** Lets an entity with this model play clips. For a spawned model it is the root: anim.add(ctx, ctx.spawnModel(hero).root, hero, { play: "Idle" }). */
  add(ctx, e, model, options = {}) {
    ctx.add(e, Pose, {});
    ctx.add(e, Animator, {
      model: keyOf(model),
      sources: list((options.clips ?? []).map(keyOf)),
      names: Object.entries(options.joints ?? {}).map(([theirs, ours]) => `${theirs}=${ours}`).join("\n"),
      motion: options.motion ?? "",
      turns: options.turns ?? false,
      start: options.play ?? "",
      speed: options.speed ?? 1
    });
  },
  /** Plays a clip, fading from what the layer plays now. What plays already goes on, so that this can be said in every step. */
  play: (e, clip, options = {}) => start(e, clip, Float32Array.of(1), options),
  /** Clips in step with each other, each by its share: anim.blend(e, { Walk: 1 - t, Run: t }). New shares take effect at once. */
  blend(e, shares, options = {}) {
    const names = Object.keys(shares);
    if (!names.length) throw new RangeError("anim.blend needs at least one clip");
    start(e, list(names), Float32Array.from(names, (n) => Math.max(0, shares[n])), options);
  },
  /** A layer lets go; the first one goes back to rest. */
  stop: (e, options = {}) => ext.anim_stop(e, options.layer ?? 0, options.fade ?? 0.2),
  /** How a layer covers those below: which joints, how much, or as an addition. */
  layer(e, layer, { weight = 1, joints = [], additive = false }) {
    const all = Array.isArray(joints) ? joints.map((n) => [n, 1]) : Object.entries(joints);
    ext.anim_layer(e, layer, Float32Array.of(weight, additive ? 1 : 0), typeof additive === "string" ? additive : "", list(all.map(([n]) => n)), Float32Array.from(all, ([, w]) => w));
  },
  /** How much of shapes is there, whatever the clips say; null lets them decide again. */
  shapes(e, values) {
    const names = Object.keys(values);
    ext.anim_shapes(e, list(names), Float32Array.from(names, (n) => values[n] ?? NaN));
  },
  /** Names moments of a clip in seconds, for Mark events: anim.marks("Walk", { left: 0.1, right: 0.6 }). Of one model only, if it is given. */
  marks(clip, moments, model) {
    const all = Object.entries(moments).flatMap(([name, at]) => (typeof at === "number" ? [at] : at).map((t) => [name, t]));
    ext.anim_marks(model ? `${keyOf(model)}
${clip}` : clip, list(all.map(([n]) => n)), Float32Array.from(all, ([, t]) => t));
  },
  /** How far the clips carry the character in this step, in the world: give it to the physics as a velocity, or to anim.walk. Nothing before its first pose. */
  motion(ctx, e) {
    if (!anim.ready(e)) return { move: [0, 0, 0], turn: [0, 0, 0, 1] };
    const n = ext.anim_motion(e, ctx.dt), { rotation, scale } = Mat4.decompose(ctx.worldMatrix(e));
    return { move: Quat.rotate(rotation, Vec3.mul([n[0], n[1], n[2]], scale)), turn: [n[3], n[4], n[5], n[6]] };
  },
  /** Moves the entity by its clips, where nothing else does. */
  walk(ctx, e) {
    const { move, turn } = anim.motion(ctx, e), t = ctx.get(e, Transform);
    ctx.setTransform(e, { position: Vec3.add(t.position, move), rotation: Quat.normalize(Quat.multiply(t.rotation, turn)) });
  },
  /** Whether it had its first pose, after which it can be asked. */
  ready: (e) => ext.anim_ready(e),
  /** Where a joint is in the world: in the pose that is shown, or with `next` in the one that the clips will give at the end of this step. */
  joint(ctx, e, name, options = {}) {
    const n = ext.anim_joints(e, name, options.next ? ctx.dt : -1), m = ctx.worldMatrix(e), at = Mat4.decompose(m);
    return {
      position: Mat4.transformPoint(m, [n[0], n[1], n[2]]),
      rotation: Quat.multiply(at.rotation, [n[3], n[4], n[5], n[6]]),
      scale: Vec3.mul(at.scale, [n[7], n[8], n[9]])
    };
  },
  // What follows is for one step, after the clips and in the order it was said: say it again in every step.
  /** Bends an arm or a leg so that its last joint comes to a place: anim.reach(e, "Hand.R", handle). With three joints, those are bent. */
  reach(e, joint, target, { weight = 1, rotation, pole } = {}) {
    ext.anim_goal(e, 0, typeof joint === "string" ? joint : list(joint), Float32Array.of(...target, weight, rotation ? 1 : 0, ...rotation ?? [0, 0, 0, 1], pole ? 1 : 0, ...pole ?? [0, 0, 0]));
  },
  /** Turns the last of the joints to look at a place, each doing its part: anim.look(e, ["Neck", "Head"], player). `limit` is an angle in radians;
      `forward` is where it looks at rest in the model, +z in files that keep to glTF. */
  look(e, joints, target, { weight = 1, limit = 1.2, forward = [0, 0, 1] } = {}) {
    ext.anim_goal(e, 1, typeof joints === "string" ? joints : list(joints), Float32Array.of(...target, weight, ...forward, Math.cos(limit)));
  },
  /** Moves a joint and all that hangs on it, in the world. */
  shift: (e, joint, way) => ext.anim_goal(e, 2, joint, Float32Array.of(...way)),
  /** Turns a joint and all that hangs on it: as the joint sees it, or in the world. */
  turn: (e, joint, by, { weight = 1, world = false } = {}) => ext.anim_goal(e, 3, joint, Float32Array.of(...by, weight, world ? 1 : 0)),
  /** Puts a joint somewhere in its parent, whatever the clips say. */
  put(e, joint, { position, rotation, scale }, weight = 1) {
    ext.anim_goal(e, 4, joint, Float32Array.of((position ? 1 : 0) + (rotation ? 2 : 0) + (scale ? 4 : 0), ...position ?? [0, 0, 0], ...rotation ?? [0, 0, 0, 1], ...scale ?? [1, 1, 1], weight));
  },
  /** Puts the feet on uneven ground: legs bend, hips go down, soles lie flat. Say it in every step while the character stands on the ground, after what
      moves it; without it, or with weight 0, the feet let go of the ground. */
  feet(ctx, e, { feet, hips, ground, reach = 0.5, weight = 1, speed = 12 }) {
    if (!anim.ready(e)) return;
    const base = ctx.worldMatrix(e)[13], look = ground ?? ((origin, maxDistance) => ctx.raycast({ origin: [...origin], direction: [0, -1, 0] }, { maxDistance, ignore: e }));
    const found = feet.flatMap((name) => {
      const { position: [x, , z] } = anim.joint(ctx, e, name, { next: true }), hit = look([x, base + reach, z], reach * 2);
      return hit ? [hit.point[1] - base, ...hit.normal] : [0, 0, 1, 0];
    });
    ext.anim_feet(e, hips, list(feet), Float32Array.from(found), Float32Array.of(weight, speed));
  },
  /** Lets go of the ground, for a jump. */
  lift: (e) => ext.anim_feet(e, "", "", none, Float32Array.of(0, 12)),
  /** Hangs an entity on a joint, a sword in a hand, and returns the entity between them that moves with the joint. */
  attach(ctx, thing, to, model, joint, place = {}) {
    const at = ctx.model(model).joints.findIndex((j) => j.name === joint);
    if (at < 0) throw new RangeError(`${keyOf(model)} has no joint ${joint}`);
    const holder = ctx.spawn();
    ctx.add(holder, Transform, {}), ctx.add(holder, Bone, { joint: at }), ctx.setParent(holder, to);
    ctx.setParent(thing, holder), ctx.setTransform(thing, place);
    return holder;
  },
  /** What an entity plays, with times and weights, and what it could play. */
  state: (e) => JSON.parse(ext.anim_state(e))
};
definePackage("@haniya/animation-gltf", {
  /** { entity } tells all about one; { joints: true } with its pose as well: ten numbers for each joint, in the entity. */
  state(question) {
    const [animated, playing, milliseconds] = ext.anim_counts();
    if (question?.entity === void 0) return { animated, playing, milliseconds, entities: Array.from(ext.anim_entities(), (e) => ({ entity: e, ...anim.state(e) })).map(({ entity: e, model, playing: now }) => ({ entity: e, model, playing: now })) };
    const state = anim.state(question.entity), n = question.joints ? ext.anim_joints(question.entity, "", -1) : none;
    return { ...state, ...question.joints && { pose: Object.fromEntries(state.joints.map((name, i) => [name, Array.from(n.subarray(i * 10, i * 10 + 10))])) } };
  },
  capture(_ctx, keep) {
    const state = ext.anim_save();
    return { state, entities: Array.from(ext.anim_entities(), (e) => keep(e)) };
  },
  restore(_ctx, kept, find) {
    ext.anim_restore(kept.state, BigUint64Array.from(kept.entities, (e) => find(e) ?? 0n));
  }
});
export {
  Animator2 as Animator,
  Drives,
  Ended,
  Mark,
  anim,
  clipFrom,
  placesOf,
  weightsFor
};
