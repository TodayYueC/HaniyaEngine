// A ruined hall at night, lit by the game itself: one pass keeps the colour, normal, roughness and glow of every pixel, a second one
// finds the corners that little light reaches, and a third adds up all lanterns and draws the glowing sigil on the floor.
// Glass is drawn by the engine afterwards, as in any other game.
import { Quat, SeededRng, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, vec3 } from "@haniya/engine";
import type { AtmosphereDesc, RenderPipelineDesc, Vec3 } from "@haniya/engine";

export const LANTERNS = 120;
export const SIGIL: Vec3 = [0, 0, -2];

const stone = defineMaterial("stone", { baseColor: [0.42, 0.4, 0.44, 1], roughness: 0.85 }), tile = defineMaterial("tile", { baseColor: [0.2, 0.2, 0.25, 1], roughness: 0.35 });
const brass = defineMaterial("brass", { baseColor: [0.9, 0.62, 0.28, 1], metallic: 1, roughness: 0.28 });
const glass = defineMaterial("glass", { baseColor: [0.55, 0.85, 1, 0.28], roughness: 0.08, blend: "alpha" });
const box = defineAsset("box", () => gen.box({ width: 1, height: 1, depth: 1 })), ball = defineAsset("ball", () => gen.sphere({ radius: 0.5, segments: 32, rings: 20 }));
const shaft = defineAsset("shaft", () => gen.cylinder({ radiusTop: 0.42, radiusBottom: 0.5, height: 1, segments: 24 })), ring = defineAsset("ring", () => gen.torus({ radius: 1.5, tube: 0.13, tubeSegments: 20, segments: 72 }));

const Lantern = defineComponent("hall.Lantern", { home: vec3(), phase: f32(0), speed: f32(1) });
export const Orbit = defineComponent("hall.Orbit", { angle: f32(0.35) });

defineScene("start", (scene) => {
  const rng = new SeededRng(11n);
  scene.add("floor", { mesh: box, material: stone, position: [0, -0.56, -4], scale: [30, 1, 44] });
  for (let x = -5; x <= 5; x++)
    for (let z = -9; z <= 5; z++) scene.add(`tile${x}_${z}`, { mesh: box, material: tile, position: [x * 1.5, -0.06 + rng.float(-0.03, 0.03), z * 1.5 - 2], scale: [1.44, 0.12, 1.44], rotation: Quat.fromEuler(rng.float(-0.012, 0.012), 0, rng.float(-0.012, 0.012)) });
  for (let i = 0; i < 14; i++) {
    const side = i % 2 ? 1 : -1, z = 4 - Math.floor(i / 2) * 3.4, broken = rng.float(0, 1) < 0.35, tall = broken ? rng.float(1.2, 3) : 5;
    const pillar = scene.add(`pillar${i}`, { position: [side * 5.4, 0, z] });
    pillar.add("foot", { mesh: box, material: stone, position: [0, 0.2, 0], scale: [1.5, 0.4, 1.5] });
    pillar.add("shaft", { mesh: shaft, material: stone, position: [0, 0.4 + tall / 2, 0], scale: [1, tall, 1], rotation: Quat.fromEuler(0, rng.float(0, 6), 0) });
    if (!broken) pillar.add("head", { mesh: box, material: stone, position: [0, 5.6, 0], scale: [1.4, 0.4, 1.4] });
    else pillar.add("rubble", { mesh: shaft, material: stone, position: [-side * 1.3, 0.42, 0.5], scale: [0.9, 1.4, 0.9], rotation: Quat.fromEuler(1.57, rng.float(0, 6), 0) });
  }
  const altar = scene.add("altar", { position: [0, 0, -2] });
  altar.add("ring", { mesh: ring, material: brass, position: [0, 2.3, 0], rotation: Quat.fromEuler(0.5, 0.4, 0) });
  altar.add("ring2", { mesh: ring, material: brass, position: [0, 2.3, 0], rotation: Quat.fromEuler(1.7, 0.2, 0.5), scale: [0.8, 0.8, 0.8] });
  altar.add("orb", { mesh: ball, material: glass, position: [0, 2.3, 0], scale: [1.9, 1.9, 1.9], castShadows: false });

  for (let i = 0; i < LANTERNS; i++) {
    const home: Vec3 = [rng.float(-7, 7), rng.float(0.4, 3.6), rng.float(-17, 6)], hue = rng.float(0, 1), warm = hue < 0.6;
    const color: Vec3 = warm ? [1, 0.45 + hue * 0.3, 0.14] : hue < 0.85 ? [0.2, 0.75, 1] : [0.95, 0.25, 0.7];
    const lamp = defineMaterial(`lamp${i}`, { baseColor: [0, 0, 0, 1], emissive: [color[0] * 9, color[1] * 9, color[2] * 9], unlit: true });
    scene.add(`lantern${i}`, { mesh: ball, material: lamp, position: home, scale: [0.09, 0.09, 0.09], castShadows: false, light: { kind: "point", color, intensity: 1.3, range: 3.4, castShadows: false } })
      .with(Lantern, { home, phase: rng.float(0, 6.28), speed: rng.float(0.3, 0.9) });
  }
  scene.add("moon", { light: { kind: "directional", color: [0.55, 0.68, 1], intensity: 0.5, castShadows: true }, rotation: Quat.fromEuler(-0.75, 2.5, 0) });
  scene.add("camera", { lens: { fovY: 0.85 } }).with(Orbit);
});

export const atmosphere: AtmosphereDesc = {
  exposure: 0.9, bloom: { threshold: 1.2, intensity: 0.35 }, fog: { start: 5, density: 0.028, color: [0.035, 0.05, 0.1], sunScatter: 0, height: 0.5, heightFalloff: 0.25 },
  sky: { shader: "night", uniforms: { low: [0.05, 0.075, 0.16], high: [0.006, 0.01, 0.035], moon: [0.42, 0.5, -0.8] } }, ibl: { intensity: 0.9 },
};

export const pipeline: RenderPipelineDesc = {
  scene: "transparent",  // Everything solid is drawn and lit by the passes below.
  targets: [{ name: "color", scale: 1, format: "rgba16f" }, { name: "normal", scale: 1, format: "rgba16f" }, { name: "glow", scale: 1, format: "rg11b10f" }, { name: "occlusion", scale: 1, format: "r16f" }],
  passes: [
    { name: "surfaces", slot: "beforeOpaque", renderScene: true, shader: "surfaces", depthTarget: "sceneDepth", outputs: { color: "color", normal: "normal", glow: "glow" } },
    { name: "occlusion", slot: "beforeOpaque", shader: "occlusion", outputTarget: "occlusion", textures: { normal: "normal" } },
    { name: "light", slot: "afterOpaque", shader: "light", textures: { color: "color", normal: "normal", emitted: "glow", occlusion: "occlusion" }, uniforms: { sigil: [SIGIL[0], SIGIL[2], 3.2, 0], glow: [0.5, 1.6, 2.4] } },
  ],
};

defineSystem({
  name: "hall", reads: [Lantern, Orbit], writes: [Transform, Orbit],
  run(ctx) {
    if (ctx.tick === 0n) {
      ctx.setRenderSettings({ antialias: { taa: true } });
      ctx.setAtmosphere(atmosphere);
      ctx.setRenderPipeline(pipeline);
    }
    const time = Number(ctx.tick) * ctx.dt;
    ctx.query([Lantern, Transform], ({ count, Lantern: lamp, Transform: at }) => {
      for (let i = 0; i < count; i++) {
        const t = time * lamp.speed[i]! + lamp.phase[i]!;
        at.position.set([lamp.home[i * 3]! + Math.sin(t) * 0.9, lamp.home[i * 3 + 1]! + Math.sin(t * 1.7) * 0.3, lamp.home[i * 3 + 2]! + Math.cos(t * 0.8) * 0.9], i * 3);
      }
    });
    const camera = ctx.sceneObject("start", "camera")!, angle = ctx.get(camera, Orbit)!.angle + (0.05 + ctx.action("right") - ctx.action("left")) * ctx.dt;
    ctx.set(camera, Orbit, { angle });
    const turn = Math.sin(angle) * 0.5;
    ctx.set(camera, Transform, { position: [Math.sin(turn) * 9, 3, -2 + Math.cos(turn) * 9], rotation: Quat.fromEuler(-0.13, turn, 0) });
  },
});
