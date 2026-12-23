// A cloud made of noise in a 3D texture, over a floor whose tiles are whole numbers in an integer texture.
import { DataTexture, Quat, SeededRng, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, geometry } from "@haniya/engine";
import { cloud } from "./noise.js";

const SIDE = 48, LOW = [-3, 1.2, -2] as const, HIGH = [3, 4.2, 2] as const;
const SUN = Quat.fromEuler(-0.9, 0.7, 0);

const noise = defineAsset("noise", () => gen.image({
  ...new DataTexture({ width: SIDE, height: SIDE, depth: SIDE, dimension: "3d", format: "r16" }).fill((x, y, z) => cloud(x / SIDE, y / SIDE, z / SIDE)), usage: "data",
}));
const tiles = defineAsset("tiles", ({ seed }) => {
  const rng = new SeededRng(seed);
  return gen.image({ ...new DataTexture({ width: 16, height: 16, format: "r8ui" }).fill(() => rng.int(0, 7)), usage: "data", filter: "nearest" });
});

const vapour = defineMaterial("vapour", {
  shader: "cloud", unlit: true, blend: "premultiplied", depthWrite: false, textures: { noise },
  uniforms: { low: [...LOW], high: [...HIGH], sun: Quat.rotate(SUN, [0, 0, 1]), cover: 0.5 },
});
const ground = defineMaterial("ground", { shader: "floor", textures: { tiles } });

export const Orbit = defineComponent("demo.Orbit", { angle: f32(0.5), cover: f32(0.46) });
defineScene("start", (scene) => {
  scene.add("cloud", { mesh: gen.box({ width: HIGH[0] - LOW[0], height: HIGH[1] - LOW[1], depth: HIGH[2] - LOW[2] }), material: vapour, position: [0, (LOW[1] + HIGH[1]) / 2, 0], castShadows: false });
  scene.add("floor", { mesh: geometry.plane({ width: 14, depth: 14 }), material: ground });
  scene.add("sun", { light: { kind: "directional", intensity: 1.5, color: [1, 0.94, 0.84], castShadows: true }, rotation: SUN });
  scene.add("camera", { lens: { fovY: 0.8 } }).with(Orbit);
});

defineSystem({
  name: "orbit", reads: [Orbit], writes: [Transform, Orbit],
  run(ctx) {
    if (ctx.tick === 0n) ctx.setAtmosphere({ sky: { zenith: [0.16, 0.34, 0.66], horizon: [0.62, 0.74, 0.86], ground: [0.3, 0.32, 0.35] }, fog: { enabled: false }, ibl: { intensity: 0.6 } });
    const camera = ctx.sceneObject("start", "camera")!, { angle: was, cover: before } = ctx.get(camera, Orbit)!;
    const angle = was + (ctx.action("right") - ctx.action("left")) * ctx.dt, cover = Math.min(0.7, Math.max(0.3, before + (ctx.action("thin") - ctx.action("thick")) * 0.2 * ctx.dt));
    ctx.set(camera, Orbit, { angle, cover });
    ctx.set(camera, Transform, { position: [Math.sin(angle) * 9, 4.6, Math.cos(angle) * 9], rotation: Quat.fromEuler(-0.26, angle, 0) });
  },
});
