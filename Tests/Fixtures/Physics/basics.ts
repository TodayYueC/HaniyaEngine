// Stacks, slopes, rays, sensors, layers, baked and generated collision, conveyors and moving platforms.
import { MeshInstance, Quat, Transform, asset, defineAsset, defineScene, defineSystem, gen, geometry, type EntityId, type MeshHandle } from "@haniya/engine";
import { Body, Collider, Contact, physics } from "@haniya/physics-jolt";

physics.configure({ layers: ["ghost", "debris"], apart: [["ghost", "debris"]] });

const crate = defineAsset("crate", () => gen.box({ width: 1, height: 1, depth: 1 }));
const ball = defineAsset("ball", () => gen.sphere({ radius: 0.5 }));
const ring = defineAsset("ring", () => gen.torus({ radius: 1.5, tube: 0.4 }));
defineAsset("ring.collision", () => gen.collision(gen.torus({ radius: 1.5, tube: 0.4 }), { kind: "parts", parts: 24 }));
defineAsset("ground.collision", () => gen.collision(gen.box({ width: 60, height: 1, depth: 60 }), { kind: "mesh" }));
const ground = defineAsset("ground", () => gen.box({ width: 60, height: 1, depth: 60 }));
const color = (r: number, g: number, b: number) => ({ baseColor: [r, g, b, 1] as [number, number, number, number] });

defineScene("main", (s) => {
  s.add("ground", { model: ground, position: [0, -0.5, 0] }).with(Collider, { baked: "ground.collision" });
  for (let i = 0; i < 10; ++i) s.add(`crate${i}`, { mesh: gen.box({ width: 1, height: 1, depth: 1 }), material: color(0.8, 0.5, 0.2), position: [0, 0.5 + i, 0] }).with(Collider).with(Body);
  // Two slopes of 25 degrees: one box holds by friction, the other slides.
  const lean = Math.PI / 180 * 25, turn: [number, number, number, number] = [0, 0, Math.sin(-lean / 2), Math.cos(lean / 2)];
  for (const [name, z, friction] of [["rough", 6, 1], ["smooth", 9, 0.05]] as const) {
    s.add(`${name}Slope`, { mesh: gen.box({ width: 10, height: 0.5, depth: 2 }), material: color(0.4, 0.5, 0.6), position: [-8, 3, z], rotation: turn }).with(Collider, { friction });
    s.add(name, { mesh: gen.box({ width: 1, height: 1, depth: 1 }), material: color(0.3, 0.7, 0.9), position: [-8 + 0.76 * Math.sin(lean), 3 + 0.76 * Math.cos(lean), z], rotation: turn }).with(Collider, { friction }).with(Body);
  }
  s.add("zone", { position: [8, 1, 0] }).with(Collider, { size: [2, 2, 2], sensor: true });
  s.add("faller", { model: ball, position: [8, 6, 0] }).with(Collider, { shape: "sphere", bounce: 0.6 }).with(Body);
  s.add("ghostFloor", { mesh: gen.box({ width: 3, height: 0.2, depth: 3 }), material: color(0.9, 0.9, 0.9), position: [8, 2, 6] }).with(Collider, { layer: "ghost" });
  s.add("through", { model: crate, position: [8, 4, 5.4], scale: [0.5, 0.5, 0.5] }).with(Collider, { layer: "debris" }).with(Body);
  s.add("stopped", { model: crate, position: [8, 4, 6.8], scale: [0.5, 0.5, 0.5] }).with(Collider).with(Body);
  // A ball falls through the ring, whose hull would stop it.
  s.add("ring", { model: ring, position: [-8, 1.5, -6] }).with(Collider, { baked: "ring.collision" }).with(Body, { kind: "kinematic" });
  s.add("dropped", { model: ball, position: [-8, 5, -6], scale: [0.8, 0.8, 0.8] }).with(Collider, { shape: "sphere" }).with(Body);
  s.add("belt", { mesh: gen.box({ width: 8, height: 0.4, depth: 2 }), material: color(0.2, 0.2, 0.2), position: [0, 0.2, -8] }).with(Collider, { surface: [2, 0, 0], friction: 1 });
  s.add("carried", { model: crate, position: [-3, 0.9, -8] }).with(Collider, { friction: 1 }).with(Body);
  s.add("lift", { mesh: gen.box({ width: 3, height: 0.4, depth: 3 }), material: color(0.7, 0.3, 0.3), position: [14, 0.2, -6] }).with(Collider).with(Body, { kind: "kinematic" });
  s.add("rider", { model: crate, position: [14, 0.9, -6] }).with(Collider).with(Body);
  s.add("bullet", { mesh: gen.sphere({ radius: 0.05 }), material: color(1, 1, 0), position: [20, 1, 0] }).with(Collider, { shape: "sphere" }).with(Body, { bullet: true, gravity: 0, velocity: [-600, 0, 0] });
  s.add("wall", { mesh: gen.box({ width: 0.05, height: 2, depth: 2 }), material: color(0.9, 0.9, 1), position: [16, 1, 0] }).with(Collider);
  // From a file, with triangles as they are, and something that falls on its roof.
  s.add("lodge", { model: asset.model("assets/lodge.glb"), position: [-18, 0, 12] }).with(Collider, { shape: "mesh" });
  s.add("visitor", { model: crate, position: [-18, 12, 12], scale: 0.5 }).with(Collider).with(Body);
  s.add("sun", { light: { kind: "directional", intensity: 1.2 }, rotation: Quat.fromEuler(-1.1, 0.4, 0) });
  s.add("eye", { lens: { fovY: 0.8 }, position: [2, 12, 30], rotation: Quat.fromEuler(-0.35, 0, 0) });
});

// A trampoline that the script makes and bends: what lies on it follows.
let sheet: { entity: EntityId; mesh: MeshHandle; rest: Float32Array } | undefined, guest: EntityId | undefined;
defineSystem({
  name: "sheet", after: ["lift"], reads: [], writes: [Transform, MeshInstance, Collider, Body],
  run(ctx) {
    if (ctx.tick === 3n) {
      const shape = geometry.plane({ width: 4, depth: 4, segmentsX: 8, segmentsZ: 8 }), mesh = ctx.createMesh({ ...shape, attributes: {} }), entity = ctx.spawn();
      ctx.add(entity, Transform, { position: [20, 2, 8] });
      ctx.add(entity, MeshInstance, { mesh });
      ctx.add(entity, Collider, { shape: "mesh" });
      sheet = { entity, mesh, rest: shape.positions };
      const stone = geometry.torus({ radius: 0.4, tube: 0.2 });
      guest = ctx.spawn({ member: "guest" });
      ctx.add(guest, Transform, { position: [20, 4, 8] });
      ctx.add(guest, MeshInstance, { mesh: ctx.createMesh(stone) });
      ctx.add(guest, Collider, { shape: "hull" });
      ctx.add(guest, Body);
    }
    if (ctx.tick === 150n) ctx.updateMesh(sheet!.mesh, { vertices: { offset: 0, data: sheet!.rest.map((v, i) => (i % 3 === 1 ? v - 1 : v)) } });
  },
});

let entered = 0, left = 0, strongest = 0;
defineSystem({
  name: "watch", phase: "PostGame", reads: [Contact, Collider, Transform], writes: [],
  run(ctx) {
    for (const hit of ctx.events(Contact)) {
      if (!hit.sensor) strongest = Math.max(strongest, hit.speed);
      else if (hit.begins) ++entered;
      else ++left;
    }
    if (ctx.input.keyDown("KeyD")) physics.draw(ctx);
    if (ctx.input.keyPressed("KeyR")) {
      const down = physics.raycast([0, 20, 0], [0, -1, 0], 50)!, name = ctx.sceneObject("main", "crate9");
      const side = physics.raycastAll([-20, 0.5, 0], [1, 0, 0], 50), none = physics.raycast([0, 50, 0], [0, 1, 0], 50);
      const many = physics.raycasts(Float32Array.of(0, 20, 0, 0, -1, 0, 50, 100, 1, 0, 0, 1, 0, 5, 8, 20, 6, 0, -1, 0, 50));
      const wide = physics.sweep({ sphere: 0.5 }, [0, 20, 0], [0, -1, 0], 50)!;
      const inside = physics.overlap({ box: [0.5, 30, 0.5] }, [0, 5, 0], { except: ctx.sceneObject("main", "ground")! });
      console.log("asked " + JSON.stringify({
        down: [down.distance, down.entity === name, ...down.normal], side: side.map((hit) => hit.distance), none, many: many.map((hit) => hit?.distance ?? null), wide: wide.distance,
        inside: inside.length, debris: physics.raycast([8, 20, 5.4], [0, -1, 0], 50, { layers: ["debris"] })?.distance, sensors: physics.raycast([8, 20, 0], [0, -1, 0], 50, { sensors: true })!.distance,
        touching: physics.contacts(ctx.sceneObject("main", "crate5")!).length,
      }));
    }
    if (ctx.input.keyPressed("KeyT")) {
      const at = (name: string) => ctx.get(ctx.sceneObject("main", name)!, Transform)!.position;
      console.log("told " + JSON.stringify({
        entered, left, strongest, guest: ctx.get(guest!, Transform)!.position[1], deep: physics.penetrations().length,
        ...Object.fromEntries(["crate0", "crate9", "rough", "smooth", "faller", "through", "stopped", "dropped", "carried", "rider", "bullet", "visitor"].map((name) => [name, at(name)])),
      }));
    }
  },
});
defineSystem({
  name: "lift", reads: [], writes: [Transform],
  run(ctx) {
    const lift = ctx.sceneObject("main", "lift")!;
    ctx.set(lift, Transform, { position: [14, 0.2 + Math.min(3, Number(ctx.tick) / 60), -6] });
  },
});
