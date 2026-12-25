// Stone, a sky with its light and the colours of film, all written as shaders. The build draws them once and the game shows
// images; L switches to the same shaders running in every frame.
import { MeshInstance, Quat, bake, bool, defineAsset, defineComponent, defineMaterial, defineScene, defineSky, defineSystem, gen } from "@haniya/engine";
import type { EntityId } from "@haniya/engine";

const stone = { roughness: 0.8, metallic: 0 };
const mossy = defineMaterial("mossy", bake.material({ ...stone, shader: "mossy", width: 1024, height: 1024 }));
const mossyLive = defineMaterial("mossyLive", { ...stone, shader: "mossy" });
const evening = defineSky("evening", { shader: "evening", size: 1024 });
const film = defineAsset("film", bake.grade({ shader: "film", uniforms: { warmth: 1 } }));

const slab = defineAsset("slab", () => gen.box({ width: 2, height: 2, depth: 2 })), ball = defineAsset("ball", () => gen.sphere({ radius: 1, segments: 96, rings: 48 }));
const ring = defineAsset("ring", () => gen.torus({ radius: 1.1, tube: 0.42, segments: 128, tubeSegments: 48 }));

export const Look = defineComponent("baked.Look", { live: bool(false) });

defineScene("start", (scene) => {
  const material = mossy;
  for (let x = -6; x <= 6; x++) for (let z = -9; z <= 3; z++) scene.add(`floor${x}_${z}`, { mesh: slab, material, position: [x * 2, -1, z * 2] });
  for (const [i, x] of [-6, -2, 2, 6].entries()) {
    scene.add(`pillar${i}`, { mesh: slab, material, position: [x, 2, -4 - (i % 2) * 2], scale: [0.7, 2, 0.7] });
    scene.add(`top${i}`, { mesh: ball, material, position: [x, 4.8, -4 - (i % 2) * 2], scale: [0.9, 0.9, 0.9] });
  }
  scene.add("ring", { mesh: ring, material, position: [0, 1.5, 0.5], rotation: Quat.fromEuler(0.2, 0.5, 0) });
  scene.add("mirror", { mesh: ball, material: { roughness: 0.05, metallic: 1 }, position: [3.2, 1, 1.4] });
  scene.add("sun", { light: { kind: "directional", color: [1, 0.62, 0.36], intensity: 3, castShadows: true }, rotation: Quat.look([-0.55, -0.28, 0.78]) });
  scene.add("camera", { lens: { fovY: 0.9 }, position: [0, 2.6, 8], rotation: Quat.fromEuler(-0.08, 0, 0) }).with(Look);
});

defineSystem({
  name: "look", reads: [Look], writes: [Look, MeshInstance],
  run(ctx) {
    const camera = ctx.sceneObject("start", "camera")!;
    if (ctx.tick > 0n && !ctx.actionPressed("live")) return;
    const live = ctx.tick === 0n ? ctx.input.launch.arguments.includes("--live") : !ctx.get(camera, Look)!.live;
    ctx.set(camera, Look, { live });
    const from = ctx.material(live ? "mossy" : "mossyLive"), to = ctx.material(live ? "mossyLive" : "mossy");
    ctx.query([MeshInstance], ({ entities }) => {
      for (const id of entities as Iterable<EntityId>) if (ctx.get(id, MeshInstance)!.materials[0] === from) ctx.set(id, MeshInstance, { material: to });
    });
    if (ctx.tick === 0n) ctx.setRenderSettings({ antialias: { taa: true } });
    ctx.setAtmosphere({
      sky: live ? { shader: "evening" } : { baked: evening }, toneMap: "acesFilmic", bloom: { enabled: true, intensity: 0.05 }, fog: { enabled: false },
      lut: live ? {} : { baked: ctx.texture("film") },
    });
    ctx.setRenderPipeline({ passes: live ? [{ name: "film", shader: "film", uniforms: { warmth: 1 }, slot: "afterPost" }] : [] });
  },
});
