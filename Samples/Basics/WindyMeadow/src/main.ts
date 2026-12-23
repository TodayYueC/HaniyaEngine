// What the game sees of its own world. Rays from the sky put the sheep on the hills, the flower under the mouse is found in the picture, for only
// the shader knows where the wind has bent it, a compute shader measures the light, and Space hangs a photo on the board.
import { DataTexture, MeshInstance, Quat, SeededRng, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, geometry } from "@haniya/engine";
import type { BufferHandle, EntityId, GpuProblem, MaterialHandle, Pending, PickedPoint, ReadPixels, TextureHandle } from "@haniya/engine";

const GROUND = 2, SIZE = 40;
const height = (x: number, z: number) => 1.6 * Math.sin(x * 0.27) * Math.cos(z * 0.22) + 0.5 * Math.sin(x * 0.7 + z * 0.5);

const hills = defineAsset("hills", () => {
  const land = geometry.plane({ width: SIZE, depth: SIZE, segmentsX: 80, segmentsZ: 80 });
  for (let i = 0; i < land.positions.length; i += 3) land.positions[i + 1] = height(land.positions[i]!, land.positions[i + 2]!);
  return gen.mesh(geometry.normals(land));
});
const painted = (mesh: ReturnType<typeof geometry.sphere>, r: number, g: number, b: number) => ({ ...mesh, colors: new Float32Array(mesh.positions.length / 3 * 4).map((_, i) => [r, g, b, 1][i % 4]!) });
const flower = defineAsset("flower", () => gen.mesh(geometry.merge([
  painted(geometry.transform(geometry.cylinder({ radiusTop: 0.025, radiusBottom: 0.04, height: 1.2, segments: 8 }), { position: [0, 0.6, 0] }), 0.1, 0.35, 0.08),
  painted(geometry.transform(geometry.sphere({ radius: 0.1, segments: 16, rings: 10 }), { position: [0, 1.25, 0] }), 1, 0.75, 0.1),
  ...[0, 1, 2, 3, 4, 5].map((i) => painted(geometry.transform(geometry.sphere({ radius: 0.13, segments: 12, rings: 8 }),
    { position: [Math.cos(i * Math.PI / 3) * 0.19, 1.25, Math.sin(i * Math.PI / 3) * 0.19], scale: [1, 0.45, 1] }), 1, 1, 1)),
])));
const wool = defineAsset("wool", () => gen.mesh(geometry.merge([
  painted(geometry.transform(geometry.sphere({ radius: 0.42 }), { position: [0, 0.62, 0], scale: [0.85, 0.8, 1.2] }), 0.95, 0.93, 0.88),
  painted(geometry.transform(geometry.sphere({ radius: 0.2 }), { position: [0, 0.85, -0.55], scale: [0.8, 1, 1.1] }), 0.12, 0.1, 0.1),
  ...[[-0.2, -0.28], [0.2, -0.28], [-0.2, 0.28], [0.2, 0.28]].map(([x, z]) => painted(geometry.transform(geometry.cylinder({ radiusTop: 0.06, radiusBottom: 0.05, height: 0.4, segments: 8 }), { position: [x!, 0.2, z!] }), 0.12, 0.1, 0.1)),
])));

const grass = defineMaterial("grass", { baseColor: [0.2, 0.42, 0.12, 1], roughness: 1 }), fleece = defineMaterial("fleece", { roughness: 1 });
const petals = defineMaterial("petals", { shader: "sway", roughness: 0.8, displacementBounds: [1.6, 1, 0.1] });
const wood = defineMaterial("wood", { baseColor: [0.3, 0.18, 0.1, 1] });

export const Sheep = defineComponent("meadow.Sheep", { heading: f32(), pace: f32(1) });
export const Orbit = defineComponent("meadow.Orbit", { angle: f32(0.4) });

defineScene("start", (scene) => {
  const rng = new SeededRng(12n);
  scene.add("hills", { mesh: hills, material: grass, layers: 1 | GROUND, pickable: false });
  for (let i = 0; i < 90; i++) {
    const x = rng.float(-9, 9), z = rng.float(-9, 9), hue = rng.pick([[1, 0.35, 0.4, 1], [1, 0.85, 0.3, 1], [0.6, 0.5, 1, 1], [1, 1, 1, 1]] as const);
    scene.add(`flower${i}`, { mesh: flower, material: petals, position: [x, height(x, z) - 0.05, z], scale: rng.float(0.8, 1.3), tint: [...hue] });
  }
  for (let i = 0; i < 14; i++) scene.add(`sheep${i}`, { mesh: wool, material: fleece, position: [rng.float(-12, 12), 0, rng.float(-12, 12)], pickable: false }).with(Sheep, { heading: rng.float(0, 6.28), pace: rng.float(0.5, 1.4) });
  const board = scene.add("board", { position: [-1.5, height(-1.5, -5.5), -5.5], rotation: Quat.fromEuler(0, 0.35, 0) });
  for (const x of [-1.3, 1.3]) board.add(`post${x}`, { mesh: gen.box({ width: 0.12, height: 3, depth: 0.12 }), material: wood, position: [x, 1.2, -0.1] });
  board.add("frame", { mesh: gen.box({ width: 3.4, height: 2, depth: 0.08 }), material: wood, position: [0, 2.4, 0] });
  scene.add("sun", { light: { kind: "directional", intensity: 1.7, color: [1, 0.94, 0.82], castShadows: true }, rotation: Quat.fromEuler(-0.75, 0.7, 0) });
  scene.add("camera", { lens: { fovY: 0.8 } }).with(Orbit);
});

// geometry.plane lies on the ground with its first row away from us; standing up, that is the top.
const upright = (width: number, tall: number) => geometry.transform(geometry.plane({ width, depth: tall }), { rotation: Quat.fromEuler(Math.PI / 2, 0, 0) });

/** What the game has found out so far, for the screen and the tests. */
export const seen = { flower: null as EntityId | null, at: null as readonly number[] | null, brightness: 0, photos: 0, problem: "" };
let look: Pending<PickedPoint | null, GpuProblem> | undefined, light: Pending<ArrayBuffer, GpuProblem> | undefined, photo: Pending<ReadPixels, GpuProblem> | undefined;
let total: BufferHandle | undefined, print: { texture: TextureHandle; material: MaterialHandle } | undefined;

defineSystem({
  name: "sheep", reads: [Sheep, MeshInstance], writes: [Transform, Sheep],
  run(ctx) {
    ctx.query([Sheep, Transform], ({ count, entities, Sheep: s, Transform: t }) => {
      for (let i = 0; i < count; i++) {
        let x = t.position[i * 3]!, z = t.position[i * 3 + 2]!;
        if (x * x + z * z > 150) s.heading[i] = Math.atan2(x, z);  // Back to the middle.
        else s.heading[i]! += Math.sin(Number(ctx.tick) * 0.01 + i * 2) * 0.01;
        const heading = s.heading[i]!;
        x -= Math.sin(heading) * s.pace[i]! * ctx.dt;
        z -= Math.cos(heading) * s.pace[i]! * ctx.dt;
        const ground = ctx.raycast({ origin: [x, 20, z], direction: [0, -1, 0] }, { layers: GROUND, ignore: entities[i]! as EntityId });
        if (!ground) continue;
        t.position.set(ground.point, i * 3);
        t.rotation.set(Quat.multiply(Quat.fromTo([0, 1, 0], ground.normal), Quat.fromEuler(0, heading, 0)), i * 4);
      }
    });
  },
});

defineSystem({
  name: "look", after: ["sheep"], reads: [MeshInstance], writes: [Transform, Orbit, MeshInstance],
  run(ctx) {
    const { input } = ctx;
    if (ctx.tick === 0n) {
      total = ctx.createBuffer({ name: "total", size: 4, usage: ["storage"] });
      ctx.setAtmosphere({ sky: { zenith: [0.2, 0.45, 0.8], horizon: [0.75, 0.85, 0.92], ground: [0.7, 0.8, 0.85] }, fog: { color: [0.75, 0.85, 0.92], density: 0.012 } });
      ctx.setRenderPipeline({ passes: [{ name: "light", kind: "compute", slot: "beforePost", shader: "light", dispatch: [1, 1, 1], textures: { image: "sceneColor" }, buffers: { total: { buffer: total, access: "write" } } }] });
    }
    const camera = ctx.sceneObject("start", "camera")!, angle = ctx.get(camera, Orbit)!.angle + (ctx.action("right") - ctx.action("left")) * ctx.dt;
    ctx.set(camera, Orbit, { angle });
    ctx.set(camera, Transform, { position: [Math.sin(angle) * 13, 5.4, Math.cos(angle) * 13], rotation: Quat.fromEuler(-0.24, angle, 0) });

    // One question after the other: the next goes out when the last is answered.
    if (look?.state === "done" && look.value?.entity !== seen.flower) {
      if (seen.flower !== null) ctx.set(seen.flower, MeshInstance, { params: [0, 0, 0, 0] });
      if (look.value) ctx.set(look.value.entity, MeshInstance, { params: [1, 0, 0, 0] });
      seen.flower = look.value?.entity ?? null;
      seen.at = look.value?.point ?? null;
    }
    if (look?.state !== "waiting") look = ctx.pick(input.mouseX, input.mouseY);
    if (light?.state === "done") seen.brightness = new Float32Array(light.value)[0]!;
    if (light?.state === "failed") seen.problem = light.error.code;
    if (light?.state !== "waiting" && total) light = ctx.readBuffer(total);

    if (ctx.actionPressed("photo") && !photo) photo = ctx.readTarget("picture");
    if (photo?.state === "done") {
      const { width, height: rows, data } = photo.value;
      // Every fourth pixel is enough for the board.
      const small = new DataTexture({ width: width >> 2, height: rows >> 2, srgb: true }).fill((x, y) => [0, 1, 2, 3].map((c) => data[(y * 4 * width + x * 4) * 4 + c]! / 255) as [number, number, number, number]);
      if (print) ctx.replaceTexture(print.texture, small);
      else {
        const texture = ctx.createTexture(small), board = ctx.sceneObject("start", "board")!;
        print = { texture, material: ctx.createMaterial({ name: "photo", unlit: true, baseTexture: texture }) };
        const paper = ctx.spawn();
        ctx.add(paper, Transform, { position: [0, 2.4, 0.05] });
        ctx.setParent(paper, board);
        ctx.add(paper, MeshInstance, { mesh: ctx.createMesh(upright(3.2, 1.8)), material: print.material });
      }
      seen.photos++;
    }
    if (photo && photo.state !== "waiting") photo = undefined;
  },
});
