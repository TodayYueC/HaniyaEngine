/** 2D physics by Box2D, on the plane of x and y. README.md beside this package shows how to use it. */
import { definePackage, ext, type EntityId, type ReadonlyVec2, type SavedPointer, type StepContext } from "@haniya/engine";
import { contacts, overlap, penetrations, raycast, raycastAll, raycasts, slide, sweep, sweepAll } from "./queries";
import { configure, gravity } from "./settings";

export { Body, Collider, Contact, Joint, JointBroke } from "./components";
export type { Ask, Hit, Shape, Slid } from "./queries";
export type { Settings } from "./settings";

const flat = (points: Float32Array | readonly ReadonlyVec2[]): Float32Array => (points instanceof Float32Array ? points : Float32Array.from((points as readonly ReadonlyVec2[]).flat()));
const push = (kind: number) => (entity: EntityId, value: ReadonlyVec2, at?: ReadonlyVec2): void =>
  ext.physics2d_push(entity, kind, Float32Array.of(...value, ...(at ?? [])));

const colors = [[0.45, 0.6, 0.8], [0.3, 1, 0.4], [0.25, 0.5, 0.3], [1, 0.85, 0.2]] as const;

export const physics = {
  configure, gravity,
  raycast, raycastAll, raycasts, sweep, sweepAll, overlap, contacts, penetrations, slide,
  /** Changes the speed at once: kilograms times units in a second. At a point of the world it also turns the body. Takes effect in the physics of this step. */
  impulse: push(0),
  /** Pushes during this step; call it in every step that pushes. */
  force: push(1),
  /** Changes the spin at once, */
  twist: (entity: EntityId, value: number): void => ext.physics2d_push(entity, 2, Float32Array.of(value, 0)),
  /** or during this step. */
  torque: (entity: EntityId, value: number): void => ext.physics2d_push(entity, 3, Float32Array.of(value, 0)),
  /** A shape for Collider.baked from the corners of any outline that does not cross itself, hollows included; the same name again replaces it. */
  putOutline: (name: string, points: Float32Array | readonly ReadonlyVec2[]): void => ext.physics2d_put(name, flat(points), 0),
  /** Ground that things glide over without catching on its corners: a line that is solid from one side, the left as it goes, so ground runs from right to
      left and a closed cave goes around clockwise. */
  putLine: (name: string, points: Float32Array | readonly ReadonlyVec2[], closed = false): void => ext.physics2d_put(name, flat(points), closed ? 2 : 1),
  /** Forgets a shape that was put. Colliders that have it keep it. */
  drop: (name: string): boolean => ext.physics2d_drop(name),
  /** Draws the shapes around a point over captures and the preview: blue what stays, green what moves, dark green asleep, yellow sensors. */
  draw(ctx: StepContext, options: { around?: ReadonlyVec2; radius?: number; entity?: EntityId; z?: number } = {}): void {
    if (!ctx.debug.enabled) return;
    const [x, y] = options.around ?? [0, 0], z = options.z ?? 0, lines = ext.physics2d_lines(Float32Array.of(x, y, options.radius ?? 1e6), options.entity ?? null);
    for (let i = 0; i < lines.length; i += 5) ctx.debug.line([lines[i]!, lines[i + 1]!, z], [lines[i + 2]!, lines[i + 3]!, z], { color: colors[lines[i + 4]!]! });
  },
};

interface Question {
  /** What touches this entity. */
  entity?: EntityId;
  ray?: { from: ReadonlyVec2; direction: ReadonlyVec2; distance?: number };
  /** Everything that is deeper in something than this, in units. */
  penetrations?: number;
}

definePackage("@haniya/physics-box2d", {
  state(question?: Question) {
    const [still, dynamic, dynamicAwake, kinematic, joints, touching, shapes, milliseconds] = ext.physics2d_counts();
    return {
      still, dynamic, dynamicAwake, kinematic, joints, touching, shapes, milliseconds, gravity: gravity(),
      ...(question?.entity !== undefined && { contacts: contacts(question.entity) }),
      ...(question?.ray && { ray: raycast(question.ray.from, question.ray.direction, question.ray.distance) }),
      ...(question?.penetrations !== undefined && { penetrations: penetrations(question.penetrations) }),
    };
  },
  capture(_ctx, keep) {
    const state = ext.physics2d_save();
    return { state, entities: Array.from(ext.physics2d_saved(), (entity) => keep(entity as EntityId)) };
  },
  restore(_ctx, kept: { state: string; entities: readonly SavedPointer[] }, find) {
    ext.physics2d_restore(kept.state, BigUint64Array.from(kept.entities, (entity) => find(entity) ?? 0n));
  },
});
