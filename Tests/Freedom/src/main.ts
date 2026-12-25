// D-010, section 7: what the build makes of a map takes nothing away from scripts. Everything here is also done to a map that a system puts
// up while the game runs (variant.ts), and both have to look the same.
import { Lens, Light, MeshInstance, Quat, Transform, defineAsset, defineComponent, defineScene, defineSystem, f32, gen, geometry, type EntityId, type MaterialHandle, type MeshHandle, type StepContext, type TextureHandle } from "@haniya/engine";
import { BUILT } from "./variant";
import { crate, loaded, things } from "./yard";

const yard = defineScene("yard", scene => {
  if (BUILT) for (const t of things) scene.add(t.name, t.material ? { mesh: t.asset, material: t.material, position: t.position, rotation: t.rotation } : { model: t.asset, position: t.position, rotation: t.rotation });
});
const later = defineAsset("later", () => gen.torus({ radius: 0.5, tube: 0.18 }), { onDemand: true });
const Turning = defineComponent("Turning", { speed: f32(0) });

const spawned = new Map<string, EntityId>();
function putUp(ctx: StepContext): void {
  for (const t of things) {
    if (t.material) {
      const entity = ctx.spawn({ member: t.name });
      ctx.add(entity, Transform, { position: t.position, rotation: t.rotation });
      ctx.add(entity, MeshInstance, { mesh: ctx.mesh(t.asset), materials: [ctx.material(t.material)] });
      spawned.set(t.name, entity);
    } else spawned.set(t.name, ctx.spawnModel(t.asset, { position: t.position, rotation: t.rotation, member: t.name }).root);
  }
}
function find(ctx: StepContext, name: string): EntityId {
  const entity = BUILT ? ctx.sceneObject(yard, name) : spawned.get(name);
  if (entity === undefined) throw new Error(`${name} is not there`);
  return entity;
}
function shownBy(ctx: StepContext, entity: EntityId): EntityId {
  if (ctx.has(entity, MeshInstance)) return entity;
  for (const child of ctx.children(entity)) if (ctx.has(child, MeshInstance)) return child;
  throw new Error("nothing below it has a mesh");
}

function counts(ctx: StepContext): string {
  const { meshes, textures, materials } = ctx.resourceStats();
  return [meshes, textures, materials].join(" ");
}

let hidden: { mesh: MeshHandle; materials: MaterialHandle[] } | undefined, made: { mesh: MeshHandle; picture: TextureHandle; paint: MaterialHandle } | undefined, early = "";
defineSystem({
  name: "yard.change", writes: [Transform, MeshInstance, Light, Lens, Turning],
  run(ctx) {
    const tick = Number(ctx.tick);
    if (tick === 0) {
      ctx.add(ctx.spawn(), Light, { kind: "directional", intensity: 2.5, castShadows: true });
      const eye = ctx.spawn();
      ctx.add(eye, Transform, { position: [0, 6.5, 8], rotation: Quat.fromEuler(-0.62, 0, 0) });
      ctx.add(eye, Lens, { fovY: 0.9 });
      if (!BUILT) putUp(ctx);
      ctx.spawnModel(loaded, { position: [-4.6, 0, 2.6] });
    }
    if (tick === 5) {
      ctx.set(find(ctx, "rock3"), Transform, { position: [-3, 1.6, 0] });
      ctx.set(find(ctx, "rock4"), Transform, { rotation: Quat.fromEuler(0.4, 0.2, 0), scale: [0.5, 2.2, 0.5] });
      ctx.set(find(ctx, "rock5"), MeshInstance, { materials: [ctx.createMaterial({ baseColor: [0.8, 0.05, 0.03, 1], roughness: 0.3 })] });
      const bent = find(ctx, "rock6"), own = ctx.readMesh(ctx.get(bent, MeshInstance)!.mesh);
      for (let i = 0; i < own.positions.length; i += 3) own.positions[i + 1] *= own.positions[i] > 0 ? 2.4 : 0.6;
      ctx.set(bent, MeshInstance, { mesh: ctx.createMesh(geometry.normals(own)) });
      const { mesh, materials } = ctx.get(find(ctx, "rock7"), MeshInstance)!;
      hidden = { mesh, materials };
      ctx.remove(find(ctx, "rock7"), MeshInstance);
      ctx.remove(find(ctx, "rock19"), MeshInstance);
      ctx.destroy(find(ctx, "rock8"));
      ctx.add(find(ctx, "rock9"), Light, { kind: "point", color: [0.2, 0.6, 1], intensity: 6, range: 5 });
      ctx.add(find(ctx, "rock11"), Turning, { speed: 0.7 });
      ctx.setParent(find(ctx, "post3"), find(ctx, "rock3"));
      // A box from a file loses all that lies above its middle.
      const box = shownBy(ctx, find(ctx, "crate")), whole = ctx.readMesh(ctx.get(box, MeshInstance)!.mesh), heights = whole.positions.filter((_, i) => i % 3 === 1);
      const middle = (Math.min(...heights) + Math.max(...heights)) / 2, keep: number[] = [];
      for (let i = 0; i < whole.indices.length; i += 3) if ([0, 1, 2].some(k => whole.positions[whole.indices[i + k] * 3 + 1] < middle)) keep.push(...whole.indices.slice(i, i + 3));
      ctx.set(box, MeshInstance, { mesh: ctx.createMesh({ positions: whole.positions, normals: whole.normals, uvs: whole.uvs, indices: keep }) });
    }
    if (tick === 9) ctx.add(find(ctx, "rock7"), MeshInstance, { ...hidden!, tint: [0.4, 1, 0.4, 1] });
    if (tick >= 5) {
      // Something new in every step, and what it replaces is given back.
      const height = 0.6 + 0.5 * Math.sin(tick / 7), mesh = ctx.createMesh(geometry.cylinder({ radiusBottom: 0.3, radiusTop: 0.1, height, segments: 24 }));
      const picture = ctx.createTexture({ width: 1, height: 1, pixels: new Uint8Array([255, (tick * 3) % 256, 40, 255]) }), of = find(ctx, "rock10");
      const paint = ctx.createMaterial({ baseTexture: picture });
      ctx.set(of, MeshInstance, { mesh, materials: [paint] });
      if (made) ctx.releaseMesh(made.mesh), ctx.releaseMaterial(made.paint), ctx.releaseTexture(made.picture);
      made = { mesh, picture, paint };
    }
    ctx.query([Transform, Turning], q => {
      for (let i = 0; i < q.count; i++) q.Transform.rotation.set(Quat.fromEuler(0, tick * q.Turning.speed[i] / 60, 0.5), i * 4);
    });
    if (tick === 5) ctx.assets.load(later);
    if (tick === 45) early = counts(ctx);
    if (tick === 40) {
      if (!ctx.assets.loaded(later)) throw new Error("what is loaded on demand is still missing");
      ctx.spawnModel(later, { position: [2.4, 0.7, 2.6] });
    }
    if (tick === 59) {
      if (counts(ctx) !== early) throw new Error(`resources pile up: ${early} became ${counts(ctx)}`);
      console.log("yard", ctx.children(find(ctx, "rock3")).length, ctx.get(find(ctx, "rock4"), Transform)!.scale[1].toFixed(2), ctx.readMesh(ctx.mesh(crate)).indices.length / 3);
    }
  },
});
