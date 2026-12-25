/** 3D physics by Jolt. README.md beside this package shows how to use it. */
import { MeshInstance, Transform, definePackage, defineSystem, ext, type EntityId, type MeshHandle, type ReadonlyVec3, type SavedPointer, type StepContext } from "@haniya/engine";
import { Soft } from "./components";
import { contacts, overlap, penetrations, raycast, raycastAll, raycasts, sweep, sweepAll, type Hit } from "./queries";
import { configure, gravity } from "./settings";

export { Body, Character, Collider, Contact, Joint, JointBroke, Soft, Vehicle, Wheel } from "./components";
export type { Ask, Hit, Shape } from "./queries";
export type { Settings } from "./settings";

const push = (kind: number) => (entity: EntityId, value: ReadonlyVec3, at?: ReadonlyVec3): void =>
  ext.physics_push(entity, kind, Float32Array.of(...value, ...(at ?? [])));

const colors = [[0.45, 0.6, 0.8], [0.3, 1, 0.4], [0.25, 0.5, 0.3], [1, 0.85, 0.2], [1, 0.4, 0.9], [0.4, 0.9, 1]] as const;

export const physics = {
  configure, gravity,
  raycast, raycastAll, raycasts, sweep, sweepAll, overlap, contacts, penetrations,
  /** Changes the speed at once, in newton seconds; at a point of the world it also turns the body. Takes effect in the physics of this step. */
  impulse: push(0),
  /** Newtons during this step; call it in every step that pushes. */
  force: push(1),
  /** Changes the spin at once, */
  twist: push(2) as (entity: EntityId, value: ReadonlyVec3) => void,
  /** or during this step, in newton metres. */
  torque: push(3) as (entity: EntityId, value: ReadonlyVec3) => void,
  /** A shape for Collider.baked from triangles that the script made, such as a piece of terrain; the same name again replaces it. */
  putMesh: (name: string, positions: Float32Array, indices: Uint32Array): void => ext.physics_putMesh(name, positions, indices),
  /** The convex hull of points, for things that move. */
  putHull: (name: string, positions: Float32Array, density = 1000): void => ext.physics_putHull(name, positions, density),
  /** Ground from side x side heights, row after row along x and from -z to +z, around the origin; NaN is a hole. Smaller and faster than triangles. */
  putHeights: (name: string, heights: Float32Array, side: number, size: readonly [width: number, depth: number]): void => ext.physics_putHeights(name, heights, side, Float32Array.from(size)),
  /** Forgets a shape that was put. Colliders that have it keep it. */
  drop: (name: string): boolean => ext.physics_drop(name),
  /** Draws the shapes around a point over captures and the preview: blue what stays, green what moves, dark green asleep, yellow sensors, pink characters. */
  draw(ctx: StepContext, options: { around?: ReadonlyVec3; radius?: number; entity?: EntityId } = {}): void {
    if (!ctx.debug.enabled) return;
    const [x, y, z] = options.around ?? [0, 0, 0], lines = ext.physics_lines(Float32Array.of(x, y, z, options.radius ?? 100), options.entity ?? null);
    for (let i = 0; i < lines.length; i += 7)
      ctx.debug.line([lines[i]!, lines[i + 1]!, lines[i + 2]!], [lines[i + 3]!, lines[i + 4]!, lines[i + 5]!], { color: colors[lines[i + 6]!]! });
  },
};

// The mesh of a soft body follows it; every one gets a mesh of its own.
defineSystem({
  name: "physics.soft", phase: "PostGame", reads: [Soft, Transform], writes: [MeshInstance],
  run(ctx) {
    for (const id of ext.physics_softs()) {
      const entity = id as EntityId, shown = ctx.has(entity, Soft) ? ctx.get(entity, MeshInstance) : undefined;
      if (!shown) continue;
      const own = ext.physics_softOwn(entity), positions = ext.physics_softPoints(entity, 0), normals = ext.physics_softPoints(entity, 1);
      if (own === shown.mesh) {
        // As createMesh puts them: positions in the first stream, normals in the second.
        ctx.updateMesh(shown.mesh, { vertices: { offset: 0, data: positions } });
        ctx.updateMesh(shown.mesh, { vertices: { offset: 0, data: normals, stream: 1 } });
        continue;
      }
      const shape = ctx.readMesh(shown.mesh);  // With `attributes`, even without any, every array is a stream of its own.
      const mesh: MeshHandle = ctx.createMesh({ ...shape, attributes: shape.attributes ?? {}, positions, normals });
      if (own) ctx.releaseMesh(own as MeshHandle);
      ext.physics_softOwn(entity, mesh);
      ctx.set(entity, MeshInstance, { mesh });
    }
    for (const mesh of ext.physics_softGone()) ctx.releaseMesh(mesh as MeshHandle);
  },
});

interface Question {
  /** What touches this entity, and what is under it. */
  entity?: EntityId;
  ray?: { from: ReadonlyVec3; direction: ReadonlyVec3; distance?: number };
  /** Everything that is deeper in something than this. */
  penetrations?: number;
}

definePackage("@haniya/physics-jolt", {
  state(question?: Question) {
    const [still, dynamic, dynamicAwake, kinematic, kinematicAwake, soft, softAwake, characters, joints, vehicles, touching, shapes, milliseconds, pushes] = ext.physics_counts();
    const found: Hit[] = question?.penetrations === undefined ? [] : penetrations(question.penetrations);
    return {
      still, dynamic, dynamicAwake, kinematic, kinematicAwake, soft, softAwake, characters, joints, vehicles, touching, shapes, milliseconds, pushes, gravity: gravity(),
      ...(question?.entity !== undefined && { contacts: contacts(question.entity) }),
      ...(question?.ray && { ray: raycast(question.ray.from, question.ray.direction, question.ray.distance) }),
      ...(question?.penetrations !== undefined && { penetrations: found }),
    };
  },
  capture(_ctx, keep) {
    const state = ext.physics_save();
    return { state, entities: Array.from(ext.physics_saved(), (entity) => keep(entity as EntityId)) };
  },
  restore(_ctx, kept: { state: string; entities: readonly SavedPointer[] }, find) {
    ext.physics_restore(kept.state, BigUint64Array.from(kept.entities, (entity) => find(entity) ?? 0n));
  },
});
