// Hardware ray tracing in a game, through its C++ extension (Extensions/). Shadows are soft and every shape stands in the
// polished floor, also the ribbon, whose mesh is new in every step. Space draws the triangles of the shapes. On a graphics
// card without ray tracing the same game runs with the shadow maps of the engine.
import { Lens, Light, MeshInstance, Quat, Transform, Vec3, defineComponent, defineSystem, f32, geometry } from "@haniya/engine";
import type { BufferHandle, MeshHandle } from "@haniya/engine";

const Spin = defineComponent("rays.Spin", { speed: f32(1) });
const Orbit = defineComponent("rays.Orbit", { angle: f32(0.5) });
const SHAPES = 2;  // A layer, for the wires.
const paints = [[0.09, 0.1, 0.13], [0.9, 0.35, 0.2], [0.95, 0.75, 0.25], [0.2, 0.55, 0.85], [0.3, 0.7, 0.45], [0.85, 0.85, 0.9]] as const;

// A tube along a closed curve around the origin.
const tube = (curve: (a: number) => Vec3, rings: number, sides: number, radius: number) => {
  const positions = new Float32Array(rings * sides * 3), normals = new Float32Array(rings * sides * 3), indices = new Uint32Array(rings * sides * 6);
  for (let i = 0, k = 0; i < rings; i++) {
    const a = i / rings * Math.PI * 2, here = curve(a), along = Vec3.normalize(Vec3.sub(curve(a + 0.01), here));
    const side = Vec3.normalize(Vec3.cross(along, here)), out = Vec3.cross(side, along);
    for (let j = 0; j < sides; j++) {
      const b = j / sides * Math.PI * 2, v = i * sides + j, n = Vec3.add(Vec3.scale(side, Math.cos(b)), Vec3.scale(out, Math.sin(b)));
      normals.set(n, v * 3);
      positions.set(Vec3.add(here, Vec3.scale(n, radius)), v * 3);
      const [next, up, upNext] = [i * sides + (j + 1) % sides, (i + 1) % rings * sides + j, (i + 1) % rings * sides + (j + 1) % sides];
      for (const index of [v, next, up, next, upNext, up]) indices[k++] = index;
    }
  }
  return { positions, normals, indices };
};
const knot = tube((a) => { const r = 0.75 + 0.3 * Math.cos(3 * a); return [r * Math.cos(2 * a), 0.35 * Math.sin(3 * a), r * Math.sin(2 * a)]; }, 160, 18, 0.15);
const ribbon = (time: number) => tube((a) => [Math.cos(a) * 3.4, Math.sin(a * 5 + time * 2) * 0.35, Math.sin(a) * 3.4], 96, 10, 0.07);
// Its places and normals in streams of their own, which can be written again without the indices.
const rewritable = ({ positions, normals, indices }: ReturnType<typeof tube>) => ({ streams: [positions, normals], vertexCount: positions.length / 3, indices, layout: { streams: [{ stride: 12 }, { stride: 12 }], attributes: [
  { name: "position", format: "f32", components: 3, offset: 0, stream: 0 }, { name: "normal", format: "f32", components: 3, offset: 0, stream: 1 }] } }) as const;
let band: MeshHandle | undefined, address: BufferHandle | undefined, wires = false;

defineSystem({
  name: "stage", writes: [Transform, MeshInstance, Lens, Light, Spin, Orbit],
  run(ctx) {
    const traced = ctx.input.nativeProblem("rays") === null;
    ctx.metric("rays", traced ? 1 : 0);
    if (ctx.tick === 0n) {
      address = ctx.createBuffer({ name: "rays", size: 16, usage: ["storage"] });
      const table = ctx.createBuffer({ name: "paints", data: new Float32Array(paints.flatMap((p) => [...p, 1])), usage: ["storage"] });
      const paint = (i: number, mirror = 0) => ctx.createMaterial({ name: `paint${i}`, baseColor: [...paints[i]!, 1], roughness: mirror ? 0.9 : 0.55,
        ...traced ? { shader: "traced", uniforms: { mirror }, buffers: { address: address!, paints: table } } : {} });
      const show = (i: number, mesh: MeshHandle, position: [number, number, number], mirror = 0, layers = 1 | SHAPES) => {
        const it = ctx.spawn();
        ctx.add(it, Transform, { position });
        ctx.add(it, MeshInstance, { mesh, material: paint(i, mirror), layers, params: [i, 0, 0, 0] });  // The extension hands params[0] to rays that hit it.
        return it;
      };
      show(0, ctx.createMesh(geometry.box({ width: 14, height: 0.2, depth: 14 })), [0, -0.1, 0], 1, 1);
      ctx.add(show(1, ctx.createMesh(knot), [0, 1.7, 0]), Spin, { speed: 0.6 });
      ctx.add(show(2, ctx.createMesh(geometry.box({ width: 1, height: 1, depth: 1 })), [-2.1, 0.9, 0.6]), Spin, { speed: -0.9 });
      show(3, ctx.createMesh(geometry.sphere({ radius: 0.7, segments: 48, rings: 24 })), [2, 0.7, 0.9]);
      const column = ctx.createMesh(geometry.cylinder({ radiusTop: 0.16, radiusBottom: 0.2, height: 3, segments: 20 }));
      for (let i = 0; i < 6; i++) { const a = i / 6 * Math.PI * 2 + 0.3; show(5, column, [Math.cos(a) * 5, 1.5, Math.sin(a) * 5]); }
      show(4, band = ctx.createMesh(rewritable(ribbon(0))), [0, 1.5, 0]);
      const sun = ctx.spawn(), camera = ctx.spawn();
      ctx.add(sun, Transform, { rotation: Quat.fromEuler(-0.8, 0.9, 0) });
      ctx.add(sun, Light, { kind: "directional", intensity: 2, color: [1, 0.94, 0.85], castShadows: !traced });
      ctx.add(camera, Transform);
      ctx.add(camera, Lens, { fovY: 0.75 });
      ctx.add(camera, Orbit);
      ctx.setAtmosphere({ sky: { zenith: [0.05, 0.09, 0.2], horizon: [0.42, 0.36, 0.4], ground: [0.16, 0.15, 0.19] }, toneMap: "agx" });
    }
    if (ctx.tick === 0n || ctx.actionPressed("wires")) {
      if (ctx.tick > 0n) wires = !wires;
      ctx.setRenderPipeline({ passes: [
        ...traced ? [{ name: "rays", native: "rays", kind: "compute", slot: "beforeOpaque", buffers: { address: { buffer: address!, access: "write" } } } as const] : [],
        ...wires ? [{ name: "wires", native: "wires", slot: "beforePost", depthTarget: "sceneDepth", uniforms: { color: [0.02, 0.03, 0.05, 1], layers: { type: "uint", value: SHAPES } } } as const] : [],
      ] });
    }
    if (ctx.tick > 0n) {
      const { positions, normals } = ribbon(Number(ctx.tick) * ctx.dt);
      ctx.updateMesh(band!, { vertices: { offset: 0, data: positions, stream: 0 } });
      ctx.updateMesh(band!, { vertices: { offset: 0, data: normals, stream: 1 } });
    }
    const turn = (ctx.action("right") - ctx.action("left")) * ctx.dt;
    ctx.query([Orbit, Transform], ({ count, Orbit: o, Transform: t }) => {
      if (!count) return;  // What the first step made comes with the second.
      const angle = o.angle[0]! += turn;
      t.position.set([Math.sin(angle) * 9, 4.2, Math.cos(angle) * 9]);
      t.rotation.set(Quat.fromEuler(-0.36, angle, 0));
    });
    ctx.query([Spin, Transform], ({ count, Spin: s, Transform: t }) => {
      for (let i = 0; i < count; i++) t.rotation.set(Quat.fromEuler(Number(ctx.tick) * 0.007 * s.speed[i]!, Number(ctx.tick) * ctx.dt * s.speed[i]!, 0), i * 4);
    });
  },
});
