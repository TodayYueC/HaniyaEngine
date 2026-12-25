// A wide land whose mesh was made while the game was built, the same one made at the start, a wall that comes in the game, and a thousand that walk about.
import { MeshInstance, Quat, Transform, defineAsset, defineScene, defineSystem, gen, geometry, type EntityId, type Vec3 } from "@haniya/engine";
import { Agent, Arrived, Block, Ground, nav } from "@haniya/navigation-recast";

const size = 240, cells = 160;
const height = (x: number, z: number): number => 6 * Math.sin(x * 0.045) * Math.cos(z * 0.05) + 0.6 * Math.sin(x * 0.4 + z * 0.3);
const land = defineAsset("land", () => {
  const plane = geometry.plane({ width: size, depth: size, segmentsX: cells, segmentsZ: cells }), positions = plane.positions.slice();
  for (let i = 0; i < positions.length; i += 3) positions[i + 1] = height(positions[i]!, positions[i + 2]!);
  return gen.mesh({ positions, indices: plane.indices! });
});
defineAsset("land.nav", () => gen.navmesh(land, { radius: 0.4, height: 1.8, cell: 0.2 }));

defineScene("main", (s) => {
  s.add("land", { model: land, material: { baseColor: [0.3, 0.4, 0.25, 1], roughness: 1 } }).with(Ground);
  s.add("sun", { light: { kind: "directional", intensity: 2.5 }, rotation: Quat.fromEuler(-0.9, 0.6, 0) });
  s.add("eye", { lens: { fovY: 0.8 }, position: [0, 90, 130], rotation: Quat.fromEuler(-0.65, 0, 0) });
});
nav.mesh("own", { radius: 0.4, height: 1.8, cell: 0.2 });

const say = (what: unknown) => console.log("told " + JSON.stringify(what));
let walkers = 0;
defineSystem({
  name: "play", reads: [MeshInstance, Arrived], writes: [Transform, Agent, Block, Ground],
  run(ctx) {
    const both = (from: Vec3, to: Vec3) => ["baked", "own"].map((mesh) => {
      const way = nav.path(from, to, { mesh });
      return way && { complete: way.complete, length: way.length, corners: way.points.length, off: Math.max(...way.points.map((p) => Math.abs(p[1] - height(p[0], p[2])))) };
    });
    if (ctx.tick === 0n) ctx.remove(ctx.sceneObject("main", "land")!, Ground), nav.mesh("baked", { baked: "land.nav" });
    if (ctx.input.keyPressed("KeyT")) say({ long: both([-100, 0, -100], [100, 0, 100]), at: nav.nearest([3, height(3, 4), 4], { mesh: "baked" })!.point[1] - height(3, 4) });
    if (ctx.input.keyPressed("KeyW")) {
      const wall = ctx.spawn();
      ctx.add(wall, Transform, { position: [0, 0, 0] }), ctx.add(wall, Block, { size: [1, 40, 60] });
    }
    if (ctx.input.keyPressed("KeyE")) say({ around: both([-8, 0, 0], [8, 0, 0]) });
    if (ctx.input.keyPressed("KeyG")) {
      const mesh = ctx.createMesh(geometry.capsule({ radius: 0.4, height: 1 })), material = ctx.createMaterial({ baseColor: [0.9, 0.5, 0.2, 1] });
      for (; walkers < 1000; ++walkers) {
        const e = ctx.spawn(), at = nav.random(ctx, { mesh: "baked" })!, to = nav.random(ctx, { mesh: "baked", around: at, radius: 60 })!;
        ctx.add(e, Transform, { position: at }), ctx.add(e, MeshInstance, { mesh, material });
        ctx.add(e, Agent, { mesh: "baked", target: to, going: true });
      }
    }
    for (const { entity } of ctx.events(Arrived)) nav.go(ctx, entity as EntityId, nav.random(ctx, { mesh: "baked", around: ctx.get(entity, Transform)!.position, radius: 60 })!);
  },
});
