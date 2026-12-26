import { MeshInstance, Transform, definePackage, defineSystem, ext } from "@haniya/engine";
import { Soft } from "./components";
import { contacts, overlap, penetrations, raycast, raycastAll, raycasts, sweep, sweepAll } from "./queries";
import { configure, gravity } from "./settings";
import { Body, Character, Collider, Contact, Joint, JointBroke, Soft as Soft2, Vehicle, Wheel } from "./components";
const push = (kind) => (entity, value, at) => ext.physics_push(entity, kind, Float32Array.of(...value, ...at ?? []));
const colors = [[0.45, 0.6, 0.8], [0.3, 1, 0.4], [0.25, 0.5, 0.3], [1, 0.85, 0.2], [1, 0.4, 0.9], [0.4, 0.9, 1]];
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
  /** Changes the speed at once, in newton seconds; at a point of the world it also turns the body. Takes effect in the physics of this step. */
  impulse: push(0),
  /** Newtons during this step; call it in every step that pushes. */
  force: push(1),
  /** Changes the spin at once, */
  twist: push(2),
  /** or during this step, in newton metres. */
  torque: push(3),
  /** A shape for Collider.baked from triangles that the script made, such as a piece of terrain; the same name again replaces it. */
  putMesh: (name, positions, indices) => ext.physics_putMesh(name, positions, indices),
  /** The convex hull of points, for things that move. */
  putHull: (name, positions, density = 1e3) => ext.physics_putHull(name, positions, density),
  /** Ground from side x side heights, row after row along x and from -z to +z, around the origin; NaN is a hole. Smaller and faster than triangles. */
  putHeights: (name, heights, side, size) => ext.physics_putHeights(name, heights, side, Float32Array.from(size)),
  /** Forgets a shape that was put. Colliders that have it keep it. */
  drop: (name) => ext.physics_drop(name),
  /** Draws the shapes around a point over captures and the preview: blue what stays, green what moves, dark green asleep, yellow sensors, pink characters. */
  draw(ctx, options = {}) {
    if (!ctx.debug.enabled) return;
    const [x, y, z] = options.around ?? [0, 0, 0], lines = ext.physics_lines(Float32Array.of(x, y, z, options.radius ?? 100), options.entity ?? null);
    for (let i = 0; i < lines.length; i += 7)
      ctx.debug.line([lines[i], lines[i + 1], lines[i + 2]], [lines[i + 3], lines[i + 4], lines[i + 5]], { color: colors[lines[i + 6]] });
  }
};
defineSystem({
  name: "physics.soft",
  phase: "PostGame",
  reads: [Soft, Transform],
  writes: [MeshInstance],
  run(ctx) {
    for (const id of ext.physics_softs()) {
      const entity = id, shown = ctx.has(entity, Soft) ? ctx.get(entity, MeshInstance) : void 0;
      if (!shown) continue;
      const own = ext.physics_softOwn(entity), positions = ext.physics_softPoints(entity, 0), normals = ext.physics_softPoints(entity, 1);
      if (own === shown.mesh) {
        ctx.updateMesh(shown.mesh, { vertices: { offset: 0, data: positions } });
        ctx.updateMesh(shown.mesh, { vertices: { offset: 0, data: normals, stream: 1 } });
        continue;
      }
      const shape = ctx.readMesh(shown.mesh);
      const mesh = ctx.createMesh({ ...shape, attributes: shape.attributes ?? {}, positions, normals });
      if (own) ctx.releaseMesh(own);
      ext.physics_softOwn(entity, mesh);
      ctx.set(entity, MeshInstance, { mesh });
    }
    for (const mesh of ext.physics_softGone()) ctx.releaseMesh(mesh);
  }
});
definePackage("@haniya/physics-jolt", {
  state(question) {
    const [still, dynamic, dynamicAwake, kinematic, kinematicAwake, soft, softAwake, characters, joints, vehicles, touching, shapes, milliseconds, pushes] = ext.physics_counts();
    const found = question?.penetrations === void 0 ? [] : penetrations(question.penetrations);
    return {
      still,
      dynamic,
      dynamicAwake,
      kinematic,
      kinematicAwake,
      soft,
      softAwake,
      characters,
      joints,
      vehicles,
      touching,
      shapes,
      milliseconds,
      pushes,
      gravity: gravity(),
      ...question?.entity !== void 0 && { contacts: contacts(question.entity) },
      ...question?.ray && { ray: raycast(question.ray.from, question.ray.direction, question.ray.distance) },
      ...question?.penetrations !== void 0 && { penetrations: found }
    };
  },
  capture(_ctx, keep) {
    const state = ext.physics_save();
    return { state, entities: Array.from(ext.physics_saved(), (entity) => keep(entity)) };
  },
  restore(_ctx, kept, find) {
    ext.physics_restore(kept.state, BigUint64Array.from(kept.entities, (entity) => find(entity) ?? 0n));
  }
});
export {
  Body,
  Character,
  Collider,
  Contact,
  Joint,
  JointBroke,
  Soft2 as Soft,
  Vehicle,
  Wheel,
  physics
};
