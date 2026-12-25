import { definePackage, ext } from "@haniya/engine";
import { contacts, overlap, penetrations, raycast, raycastAll, raycasts, slide, sweep, sweepAll } from "./queries";
import { configure, gravity } from "./settings";
import { Body, Collider, Contact, Joint, JointBroke } from "./components";
const flat = (points) => points instanceof Float32Array ? points : Float32Array.from(points.flat());
const push = (kind) => (entity, value, at) => ext.physics2d_push(entity, kind, Float32Array.of(...value, ...at ?? []));
const colors = [[0.45, 0.6, 0.8], [0.3, 1, 0.4], [0.25, 0.5, 0.3], [1, 0.85, 0.2]];
const physics = {
  configure,
  gravity,
  raycast,
  raycastAll,
  raycasts,
  sweep,
  sweepAll,
  overlap,
  contacts,
  penetrations,
  slide,
  /** Changes the speed at once: kilograms times units in a second. At a point of the world it also turns the body. Takes effect in the physics of this step. */
  impulse: push(0),
  /** Pushes during this step; call it in every step that pushes. */
  force: push(1),
  /** Changes the spin at once, */
  twist: (entity, value) => ext.physics2d_push(entity, 2, Float32Array.of(value, 0)),
  /** or during this step. */
  torque: (entity, value) => ext.physics2d_push(entity, 3, Float32Array.of(value, 0)),
  /** A shape for Collider.baked from the corners of any outline that does not cross itself, hollows included; the same name again replaces it. */
  putOutline: (name, points) => ext.physics2d_put(name, flat(points), 0),
  /** Ground that things glide over without catching on its corners: a line that is solid from one side, the left as it goes, so ground runs from right to
      left and a closed cave goes around clockwise. */
  putLine: (name, points, closed = false) => ext.physics2d_put(name, flat(points), closed ? 2 : 1),
  /** Forgets a shape that was put. Colliders that have it keep it. */
  drop: (name) => ext.physics2d_drop(name),
  /** Draws the shapes around a point over captures and the preview: blue what stays, green what moves, dark green asleep, yellow sensors. */
  draw(ctx, options = {}) {
    if (!ctx.debug.enabled) return;
    const [x, y] = options.around ?? [0, 0], z = options.z ?? 0, lines = ext.physics2d_lines(Float32Array.of(x, y, options.radius ?? 1e6), options.entity ?? null);
    for (let i = 0; i < lines.length; i += 5) ctx.debug.line([lines[i], lines[i + 1], z], [lines[i + 2], lines[i + 3], z], { color: colors[lines[i + 4]] });
  }
};
definePackage("@haniya/physics-box2d", {
  state(question) {
    const [still, dynamic, dynamicAwake, kinematic, joints, touching, shapes, milliseconds] = ext.physics2d_counts();
    return {
      still,
      dynamic,
      dynamicAwake,
      kinematic,
      joints,
      touching,
      shapes,
      milliseconds,
      gravity: gravity(),
      ...question?.entity !== void 0 && { contacts: contacts(question.entity) },
      ...question?.ray && { ray: raycast(question.ray.from, question.ray.direction, question.ray.distance) },
      ...question?.penetrations !== void 0 && { penetrations: penetrations(question.penetrations) }
    };
  },
  capture(_ctx, keep) {
    const state = ext.physics2d_save();
    return { state, entities: Array.from(ext.physics2d_saved(), (entity) => keep(entity)) };
  },
  restore(_ctx, kept, find) {
    ext.physics2d_restore(kept.state, BigUint64Array.from(kept.entities, (entity) => find(entity) ?? 0n));
  }
});
export {
  Body,
  Collider,
  Contact,
  Joint,
  JointBroke,
  physics
};
