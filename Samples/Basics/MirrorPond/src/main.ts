// A pond that mirrors its shore: a second camera below the water draws the world into a texture each frame, and its projection
// cuts away what lies under the surface. The lamp belongs to the statue alone, and the figure in the sky is made of thick lines.
import { Mat4, MeshInstance, Quat, SeededRng, Transform, Vec3, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen } from "@haniya/engine";
import type { ReadonlyVec3, TextureHandle, TransformData } from "@haniya/engine";

/** What the bits of `layers` mean here. The water is in no mirror, and the statue has a light of its own. */
export const SHORE = 1, WATER = 2, STATUE = 4;
const FOV = 0.75, ASPECT = 16 / 9, NEAR = 0.1, FAR = 200;

const stone = defineMaterial("stone", { baseColor: [0.46, 0.44, 0.42, 1], roughness: 0.9 }), moss = defineMaterial("moss", { baseColor: [0.16, 0.27, 0.12, 1], roughness: 1 });
const marble = defineMaterial("marble", { baseColor: [0.86, 0.84, 0.8, 1], roughness: 0.35 }), bark = defineMaterial("bark", { baseColor: [0.2, 0.13, 0.09, 1], roughness: 1 });
const leaves = [[0.85, 0.36, 0.1], [0.9, 0.55, 0.13], [0.62, 0.17, 0.1]].map((c, i) => defineMaterial(`leaves${i}`, { baseColor: [c[0]!, c[1]!, c[2]!, 1], roughness: 0.9 }));
const thread = defineMaterial("thread", { baseColor: [1, 0.86, 0.5, 1], emissive: [1.6, 1.1, 0.4], unlit: true, lineWidth: 5 });
const box = defineAsset("box", () => gen.box({ width: 1, height: 1, depth: 1 })), ball = defineAsset("ball", () => gen.sphere({ radius: 1, segments: 40, rings: 24 }));
const cone = defineAsset("cone", () => gen.cylinder({ radiusTop: 0, radiusBottom: 1, height: 1, segments: 9 })), pole = defineAsset("pole", () => gen.cylinder({ radiusTop: 0.7, radiusBottom: 1, height: 1, segments: 12 }));
const knot = defineAsset("knot", () => gen.torus({ radius: 0.62, tube: 0.2, tubeSegments: 24, segments: 64 }));
const figure = defineAsset("figure", () => {
  const positions: number[] = [], indices: number[] = [], count = 240;
  for (let i = 0; i < count; i++) {
    const a = (i / count) * Math.PI * 2, r = 1 + 0.35 * Math.cos(5 * a);
    positions.push(r * Math.cos(2 * a), r * Math.sin(2 * a), 0.35 * Math.sin(5 * a));
    indices.push(i, (i + 1) % count);
  }
  return gen.mesh({ topology: "lines", positions, indices });
});

export const Orbit = defineComponent("pond.Orbit", { angle: f32(0.3) });
defineScene("start", (scene) => {
  const rng = new SeededRng(5n);
  // Four banks around the water, which lies at a height of 0.
  for (const [i, [x, z, w, d]] of ([[0, -13, 40, 14], [0, 13, 40, 14], [-13, 0, 14, 12], [13, 0, 14, 12]] as const).entries())
    scene.add(`bank${i}`, { mesh: box, material: moss, position: [x, -0.85, z], scale: [w, 2, d] });
  for (let i = 0; i < 44; i++) {
    const a = (i / 44) * Math.PI * 2, out = Math.max(Math.abs(Math.cos(a)), Math.abs(Math.sin(a))), r = 6 / out + rng.float(0, 0.4), size = rng.float(0.25, 0.65);
    scene.add(`stone${i}`, { mesh: ball, material: stone, position: [Math.cos(a) * r, rng.float(-0.05, 0.2), Math.sin(a) * r], scale: [size, size * rng.float(0.5, 0.8), size * 0.9], rotation: Quat.fromEuler(rng.float(0, 1), rng.float(0, 6), 0) });
  }
  for (let i = 0; i < 26; i++) {
    const a = rng.float(0, Math.PI * 2), r = rng.float(10.5, 17), tall = rng.float(2.6, 4.8), tree = scene.add(`tree${i}`, { position: [Math.cos(a) * r, 0.1, Math.sin(a) * r], rotation: Quat.fromEuler(0, rng.float(0, 6), 0) });
    tree.add("trunk", { mesh: pole, material: bark, position: [0, tall * 0.2, 0], scale: [0.16, tall * 0.45, 0.16] });
    const colour = leaves[rng.int(0, 2)]!;
    for (let k = 0; k < 3; k++) tree.add(`crown${k}`, { mesh: cone, material: colour, position: [0, tall * (0.42 + k * 0.2), 0], scale: [1.25 - k * 0.32, tall * 0.36, 1.25 - k * 0.32] });
  }
  const statue = scene.add("statue", { position: [0, 0, 0] });
  statue.add("foot", { mesh: pole, material: stone, position: [0, 0.2, 0], scale: [1.1, 1.2, 1.1], layers: SHORE });
  statue.add("body", { mesh: knot, material: marble, position: [0, 1.75, 0], rotation: Quat.fromEuler(0.25, 0.6, 0.3), layers: SHORE | STATUE });
  statue.add("heart", { mesh: ball, material: marble, position: [0, 1.75, 0], scale: [0.3, 0.3, 0.3], layers: SHORE | STATUE });
  scene.add("water", { mesh: gen.box({ width: 13, height: 0.01, depth: 13 }), material: stone, layers: WATER, castShadows: false });
  scene.add("figure", { mesh: figure, material: thread, position: [0, 4.4, 0], castShadows: false });
  scene.add("lamp", { position: [1.6, 3, 2.4], light: { kind: "point", color: [0.35, 0.65, 1], intensity: 7, range: 8, layers: STATUE } });
  scene.add("sun", { light: { kind: "directional", color: [1, 0.72, 0.5], intensity: 2.1, castShadows: true }, rotation: Quat.fromEuler(-0.45, 2.3, 0) });
  scene.add("camera", { lens: { fovY: FOV, near: NEAR, far: FAR } }).with(Orbit);
});

/** The camera as the plane y = 0 mirrors it. Its picture is upside down, which keeps triangles the right way round. */
export function mirrored(position: ReadonlyVec3, pitch: number, yaw: number): TransformData {
  return { position: [position[0], -position[1], position[2]], rotation: Quat.fromEuler(-pitch, yaw, 0) };
}
/** A projection whose near plane is the surface of the water: only what is above it is drawn. */
export function above(camera: TransformData): number[] {
  const view = Mat4.invert(Mat4.fromTransform(camera))!, normal = Mat4.transformDirection(view, [0, 1, 0]), point = Mat4.transformPoint(view, [0, 0.02, 0]);
  const plane = [...normal, -Vec3.dot(normal, point)], projection = Mat4.perspective(FOV, ASPECT, NEAR, FAR);
  // The far corner that the plane should reach, so that the depths in between stay as fine as they can be.
  const corner = Mat4.transformPoint(Mat4.invert(projection)!, [Math.sign(normal[0]!), Math.sign(normal[1]!), 1]);
  const reach = plane[0]! * corner[0]! + plane[1]! * corner[1]! + plane[2]! * corner[2]! + plane[3]!, scale = -corner[2]! / reach;
  for (let i = 0; i < 4; i++) projection[i * 4 + 2] = plane[i]! * scale;
  return projection;
}

let picture: TextureHandle | undefined;
defineSystem({
  name: "pond", reads: [Orbit], writes: [Transform, Orbit, MeshInstance],
  run(ctx) {
    const camera = ctx.sceneObject("start", "camera")!, angle = ctx.get(camera, Orbit)!.angle + (0.04 + ctx.action("right") - ctx.action("left")) * ctx.dt;
    const pitch = -0.2, position: Vec3 = [Math.sin(angle) * 12, 4.1, Math.cos(angle) * 12];
    ctx.set(camera, Orbit, { angle });
    ctx.set(camera, Transform, { position, rotation: Quat.fromEuler(pitch, angle, 0) });
    ctx.set(ctx.sceneObject("start", "figure")!, Transform, { rotation: Quat.fromEuler(0, Number(ctx.tick) * ctx.dt * 0.4, 0) });
    if (!picture) {  // Also after the scripts were loaded anew.
      picture = ctx.createTexture({ name: "mirror", width: 1280, height: 720, format: "rgba16f", usage: ["renderTarget", "sampled"], wrap: "clamp", mipmaps: false });
      const material = ctx.createMaterial({ name: "water", shader: "water", roughness: 0.1, textures: { mirror: picture }, uniforms: { deep: [0.012, 0.035, 0.04] } });
      ctx.set(ctx.sceneObject("start", "water")!, MeshInstance, { material });
      ctx.setRenderSettings({ antialias: { msaa: 4 } });
      ctx.setAtmosphere({ sky: { zenith: [0.13, 0.22, 0.42], horizon: [0.95, 0.62, 0.42], ground: [0.2, 0.17, 0.15] }, fog: { density: 0.012, start: 12, color: [0.8, 0.56, 0.42] }, ibl: { intensity: 0.7 }, bloom: { intensity: 0.25 } });
    }
    const below = mirrored(position, pitch, angle);
    ctx.setRenderPipeline({ passes: [{ name: "mirror", slot: "beforeOpaque", renderScene: true, renderSky: true, outputTexture: picture, camera: { transform: below, lens: { near: NEAR, far: FAR, layers: SHORE, projection: above(below) } } }] });
  },
});
