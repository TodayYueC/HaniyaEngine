import { MeshInstance, Transform, defineAsset, defineScene, defineSystem, gen, type EntityId } from "@haniya/engine";
import { Collider, Soft } from "@haniya/physics-jolt";
const cloth = defineAsset("cloth", gen.plane({ width: 2, depth: 2, segmentsX: 12, segmentsZ: 12 }));
defineScene("main", (s) => { s.add("floor", { mesh: gen.box({ width: 20, height: 1, depth: 20 }), position: [0, -0.5, 0] }).with(Collider); });
let last: EntityId | undefined;
defineSystem({ name: "drop", reads: [], writes: [Transform, MeshInstance, Soft], run(ctx) {
  if (ctx.tick % 10n) return;
  if (last) ctx.destroy(last);
  last = ctx.spawn();
  ctx.add(last, Transform, { position: [0, 2, 0] });
  ctx.add(last, MeshInstance, { mesh: ctx.mesh(cloth) });
  ctx.add(last, Soft);
} });
