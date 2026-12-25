// A cartoon in flat colours: ink around the figures and a silhouette of whoever stands behind a wall. Both come from the
// stencil, a number at each pixel that one material writes and another one asks for.
import { Quat, SeededRng, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen } from "@haniya/engine";
import type { ContentNode, StaticObject, Vec3 } from "@haniya/engine";

const FIGURE = 1;
// Colours as a paint program shows them; the engine calculates with the light they stand for.
const shown = (r: number, g: number, b: number): Vec3 => [r ** 2.2, g ** 2.2, b ** 2.2];
const SKY = shown(0.98, 0.83, 0.55);

const paint = (name: string, color: Vec3) => defineMaterial(name, { shader: "flat", baseColor: [...color, 1] });
// What belongs to a figure marks its pixels...
const figure = (name: string, color: Vec3) => defineMaterial(name, {
  shader: "flat", baseColor: [...color, 1], stencil: { reference: FIGURE, pass: "replace" },
});
// ...so that its ink, the same shape a little larger, stays outside of it.
const ink = defineMaterial("ink", {
  shader: "ink", unlit: true, baseColor: [...shown(0.13, 0.08, 0.2), 1], blend: "alpha", cull: "front", uniforms: { pixels: 5 }, displacementBounds: [0.2, 0.2, 0.2],
  stencil: { compare: "notEqual", reference: FIGURE },
});
// Where something hides the figure: only behind other things, and each pixel once however many parts lie there.
const hidden = defineMaterial("hidden", {
  unlit: true, baseColor: [0.16, 0.1, 0.42, 1], depthCompare: "greater", depthWrite: false,
  blend: { color: { src: "dstColor", dst: "srcColor" } }, stencil: { compare: "notEqual", reference: FIGURE, pass: "replace" },
});

const red = figure("red", shown(0.9, 0.22, 0.2)), skin = figure("skin", shown(0.98, 0.74, 0.55)), blue = figure("blue", shown(0.13, 0.3, 0.62));
const leaf = figure("leaf", shown(0.2, 0.62, 0.38)), trunk = figure("trunk", shown(0.55, 0.3, 0.2));
const sand = paint("sand", shown(0.96, 0.72, 0.4)), brick = paint("brick", shown(0.86, 0.45, 0.33));

const body = defineAsset("body", () => gen.capsule({ radius: 0.42, height: 1.3, segments: 32 })), ball = defineAsset("ball", () => gen.sphere({ radius: 0.5, segments: 40, rings: 24 }));
const crown = defineAsset("crown", () => gen.capsule({ radius: 0.9, height: 2.2, segments: 32 })), stem = defineAsset("stem", () => gen.cylinder({ radiusTop: 0.18, radiusBottom: 0.24, height: 1.6, segments: 20 }));
const box = defineAsset("box", () => gen.box({ width: 1, height: 1, depth: 1 }));

export const Walk = defineComponent("ink.Walk", { speed: f32(4), turn: f32(0) });

defineScene("start", (scene) => {
  // One part of a figure: itself, its ink, and for the hero what shows through walls.
  const part = (under: StaticObject, name: string, mesh: ContentNode, material: ContentNode, position: Vec3, scale: Vec3 = [1, 1, 1], shows = false) => {
    const it = under.add(name, { mesh, material, position, scale });
    it.add("ink", { mesh, material: ink, castShadows: false });
    if (shows) it.add("hidden", { mesh, material: hidden, castShadows: false });
  };
  scene.add("ground", { mesh: box, material: sand, position: [0, -0.5, 0], scale: [60, 1, 60] });
  for (const [i, [x, z, wide, tall]] of ([[-3.2, 0.5, 3.4, 2.4], [2.6, -1.5, 4, 3.2], [5.4, 2.4, 2, 1.6]] as const).entries())
    scene.add(`wall${i}`, { mesh: box, material: brick, position: [x, tall / 2, z], scale: [wide, tall, 0.6] });

  const hero = scene.add("hero", { position: [-3.4, 0, -1.4] }).with(Walk);
  part(hero, "body", body, red, [0, 0.95, 0], [1, 1, 1], true);
  part(hero, "head", ball, skin, [0, 2.1, 0], [0.95, 0.95, 0.95], true);
  part(hero, "hat", ball, blue, [0, 2.42, -0.04], [1.15, 0.5, 1.15], true);
  part(hero, "nose", ball, red, [0, 2.08, 0.5], [0.2, 0.2, 0.24], true);

  const rng = new SeededRng(3n);
  for (let i = 0; i < 14; i++) {
    const angle = i / 14 * Math.PI * 2 + rng.float(-0.1, 0.1), far = rng.float(9, 15), size = rng.float(0.8, 1.4);
    const tree = scene.add(`tree${i}`, { position: [Math.cos(angle) * far, 0, Math.sin(angle) * far - 4], scale: [size, size, size] });
    part(tree, "stem", stem, trunk, [0, 0.8, 0]);
    part(tree, "crown", crown, leaf, [0, 2.4, 0]);
  }
  scene.add("sun", { light: { kind: "directional", castShadows: true }, rotation: Quat.fromEuler(-0.9, 0.8, 0) });
  scene.add("camera", { lens: { fovY: 0.75 }, position: [0, 6.5, 12], rotation: Quat.fromEuler(-0.4, 0, 0) });
});

defineSystem({
  name: "walk", reads: [Walk], writes: [Transform, Walk],
  run(ctx) {
    if (ctx.tick === 0n) ctx.setRenderSettings({ antialias: { msaa: 4 } });
    if (ctx.tick === 0n) ctx.setAtmosphere({ hdr: false, toneMap: "none", bloom: { enabled: false }, fog: { enabled: false }, ibl: { intensity: 1 }, sky: { mode: "gradient", zenith: shown(0.45, 0.75, 0.9), horizon: SKY, ground: SKY, sunIntensity: 0 } });
    const hero = ctx.sceneObject("start", "hero")!, { speed, turn } = ctx.get(hero, Walk)!;
    const x = ctx.action("right") - ctx.action("left"), z = ctx.action("back") - ctx.action("forward"), length = Math.hypot(x, z);
    if (length < 0.1) return;
    const at = ctx.get(hero, Transform)!.position, step = speed * ctx.dt / Math.max(1, length);
    const wanted = Math.atan2(x, z), next = turn + Math.atan2(Math.sin(wanted - turn), Math.cos(wanted - turn)) * Math.min(1, ctx.dt * 12);
    ctx.set(hero, Walk, { turn: next });
    ctx.set(hero, Transform, { position: [at[0] + x * step, at[1], at[2] + z * step], rotation: Quat.fromEuler(0, next, 0) });
  },
});
