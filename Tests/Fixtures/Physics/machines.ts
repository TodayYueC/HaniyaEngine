// Joints, a ragdoll, a character, a car, cloth, terrain made in pieces while the game runs, and going back to an earlier moment.
import { MeshInstance, Quat, Transform, defineAsset, defineScene, defineSystem, gen, geometry, type Quat as Turn, type StaticObject, type StepContext, type Vec3, type WorldState } from "@haniya/engine";
import { Body, Character, Collider, Joint, JointBroke, Soft, Vehicle, Wheel, physics } from "@haniya/physics-jolt";

physics.configure({ steps: 2 });
const color = (r: number, g: number, b: number) => ({ baseColor: [r, g, b, 1] as [number, number, number, number], doubleSided: true });
const box = (width: number, height: number, depth: number) => gen.box({ width, height, depth });
const stone = defineAsset("stone", () => gen.sphere({ radius: 0.4 }));

defineScene("main", (s) => {
  s.add("floor", { mesh: box(80, 1, 60), material: color(0.45, 0.5, 0.45), position: [0, -0.5, 0] }).with(Collider, { friction: 0.8 });
  // A bridge of planks held by points, and a rope that breaks.
  let before: StaticObject | undefined;
  for (let i = 0; i < 8; ++i) {
    const plank = s.add(`plank${i}`, { mesh: box(0.9, 0.15, 1.5), material: color(0.6, 0.4, 0.2), position: [-14 + i, 3, 0] }).with(Collider, { density: 500 }).with(Body);
    for (const side of [-0.7, 0.7]) plank.add(`pin${side}`, { position: [-0.5, 0, side] }).with(Joint, before ? { to: before } : {});
    if (i === 7) for (const side of [-0.7, 0.7]) plank.add(`end${side}`, { position: [0.5, 0, side] }).with(Joint);
    before = plank;
  }
  s.add("hanging", { mesh: box(1, 1, 1), material: color(0.8, 0.2, 0.2), position: [-3, 4, 0] }).with(Collider).with(Body).with(Joint, { kind: "distance", toAnchor: [-3, 8, 0], anchor: [0, 0.5, 0], breaks: 20000 });
  // A fan turned by a motor, a door with a spring, a sliding hammer.
  s.add("fan", { mesh: box(3, 0.2, 0.3), material: color(0.2, 0.6, 0.9), position: [2, 3, -8] }).with(Collider).with(Body).with(Joint, { kind: "hinge", axis: [0, 0, 1], motor: "speed", target: 3 });
  s.add("piston", { mesh: box(1, 1, 1), material: color(0.9, 0.7, 0.1), position: [6, 1, -8] }).with(Collider).with(Body, { gravity: 0 }).with(Joint, { kind: "slider", axis: [0, 1, 0], min: 0, max: 3, motor: "place", target: 2 });
  s.add("cloth", { mesh: gen.plane({ width: 3, depth: 3, segmentsX: 24, segmentsZ: 24 }), material: color(0.9, 0.3, 0.5), position: [-3, 4, 8] }).with(Soft, { bend: 0.01, pinMin: [-1.6, -0.1, -1.6], pinMax: [1.6, 0.1, -1.4] });
  s.add("post", { model: stone, position: [-3, 2, 8] }).with(Collider, { shape: "sphere" });
  s.add("balloon", { mesh: gen.sphere({ radius: 0.7, segments: 16, rings: 10 }), material: color(0.9, 0.9, 0.2), position: [2, 3, 8] }).with(Soft, { pressure: 3000, mass: 2 });
  // Steps and a ramp for the walker.
  for (let i = 0; i < 6; ++i) s.add(`stair${i}`, { mesh: box(0.6, 0.3 * (i + 1), 2), material: color(0.5, 0.5, 0.6), position: [10 + i * 0.6, 0.15 * (i + 1), 0] }).with(Collider);
  s.add("walker", { position: [7, 0, 0] }).with(Character).add("look", { mesh: gen.capsule({ radius: 0.3, height: 1.2 }), material: color(0.2, 0.8, 0.4), position: [0, 0.9, 0] });
  s.add("pusher", { position: [7, 0, 3] }).with(Character, { push: 400 }).add("look", { mesh: gen.capsule({ radius: 0.3, height: 1.2 }), material: color(0.2, 0.4, 0.8), position: [0, 0.9, 0] });
  s.add("crate", { mesh: box(0.6, 0.6, 0.6), material: color(0.7, 0.5, 0.3), position: [8.4, 0.3, 3] }).with(Collider, { density: 100 }).with(Body);
  const car = s.add("car", { mesh: box(1.8, 0.5, 4), material: color(0.8, 0.1, 0.1), position: [20, 0.9, 18] }).with(Collider).with(Body, { mass: 1200 }).with(Vehicle, { throttle: 0 });
  for (const [name, x, z, steers, drive] of [["fl", -0.9, -1.3, 0.6, 1], ["fr", 0.9, -1.3, 0.6, 1], ["bl", -0.9, 1.3, 0, 0], ["br", 0.9, 1.3, 0, 0]] as const)
    car.add(name, { mesh: gen.cylinder({ radiusTop: 0.35, radiusBottom: 0.35, height: 0.25 }), material: color(0.1, 0.1, 0.1), position: [x, -0.3, z], rotation: Quat.fromEuler(0, 0, Math.PI / 2) }).with(Wheel, { radius: 0.35, steers, drive });
  s.add("sun", { light: { kind: "directional", intensity: 2 }, rotation: Quat.fromEuler(-1.1, 0.4, 0) });
  s.add("eye", { lens: { fovY: 0.8 }, position: [2, 14, 34], rotation: Quat.fromEuler(-0.35, 0, 0) });
});

/** Ground of 17 x 17 heights, made and forgotten in pieces as a game with a large world does. */
const height = (x: number, z: number) => 1 + Math.sin(x * 0.7) * 0.5 + Math.cos(z * 0.9) * 0.4;
function chunk(ctx: StepContext, x: number, z: number) {
  const side = 17, size = 8, name = `chunk ${x} ${z}`, heights = new Float32Array(side * side), positions = new Float32Array(side * side * 3), indices: number[] = [];
  for (let j = 0; j < side; ++j)
    for (let i = 0; i < side; ++i) {
      const at = j * side + i, px = (i / (side - 1) - 0.5) * size, pz = (j / (side - 1) - 0.5) * size;
      heights[at] = height(px + x, pz + z);
      positions.set([px, heights[at]!, pz], at * 3);
      if (i && j) indices.push(at - side - 1, at - 1, at, at - side - 1, at, at - side);
    }
  physics.putHeights(name, heights, side, [size, size]);
  const ground = ctx.spawn();
  ctx.add(ground, Transform, { position: [x, 0, z] });
  ctx.add(ground, MeshInstance, { mesh: ctx.createMesh({ positions, indices: Uint32Array.from(indices), normals: positions.map((_, i) => (i % 3 === 1 ? 1 : 0)) }), materials: [ctx.createMaterial({ baseColor: [0.4, 0.6, 0.3, 1], doubleSided: true })] });
  ctx.add(ground, Collider, { baked: name });
  return { ground, name };
}
const bone = (ctx: StepContext, position: Vec3, size: Vec3, to?: { entity: bigint; anchor: Vec3; motor?: Turn }) => {
  const id = ctx.spawn();
  ctx.add(id, Transform, { position });
  ctx.add(id, MeshInstance, { mesh: ctx.createMesh(geometry.box({ width: size[0], height: size[1], depth: size[2] })), materials: [ctx.createMaterial({ baseColor: [0.9, 0.8, 0.7, 1] })] });
  ctx.add(id, Collider, { size });
  ctx.add(id, Body);
  if (to) ctx.add(id, Joint, { kind: "swingTwist", to: to.entity as typeof id, anchor: to.anchor, axis: [0, -1, 0], swing: [0.7, 0.4], min: -0.3, max: 0.3, ...(to.motor && { motor: "place", targetTurn: to.motor, strength: 200 }) });
  return id;
};
let pieces: ReturnType<typeof chunk>[] = [], saved: WorldState | undefined, broke = 0, clock = 0, then = 0, reading: ReturnType<StepContext["files"]["readText"]> | undefined;
defineSystem({
  name: "play", reads: [Character, Vehicle], writes: [Character, Vehicle, Transform, MeshInstance, Collider, Body, Joint, Wheel, Soft],
  run(ctx) {
    const tick = clock++, walker = ctx.sceneObject("main", "walker")!, now = ctx.get(walker, Character)!;
    const speed = tick < 60 || tick > 420 ? 0 : 2;
    ctx.set(walker, Character, { velocity: [speed, tick === 380 && now.grounded ? 5 : now.velocity[1], 0] });
    ctx.set(ctx.sceneObject("main", "pusher")!, Character, { velocity: [speed, 0, 0] });
    ctx.set(ctx.sceneObject("main", "car")!, Vehicle, { throttle: tick > 60 && tick < 240 ? 1 : 0, steer: tick > 150 && tick < 240 ? -0.5 : 0, brake: tick > 260 ? 1 : 0 });
    if (tick === 5) {
      pieces = [chunk(ctx, -20, -14), chunk(ctx, -12, -14)];
      const chest = bone(ctx, [-18, 6, -14], [0.6, 0.8, 0.3]);
      bone(ctx, [-18, 6.75, -14], [0.3, 0.4, 0.3], { entity: chest, anchor: [0, -0.3, 0], motor: [0, 0, 0, 1] });
      for (const side of [-0.45, 0.45]) bone(ctx, [-18 + side, 6, -14], [0.2, 0.7, 0.2], { entity: chest, anchor: [0, 0.4, 0] });
      for (const side of [-0.2, 0.2]) bone(ctx, [-18 + side, 5.1, -14], [0.22, 0.9, 0.22], { entity: chest, anchor: [0, 0.5, 0] });
    }
    if (ctx.input.keyPressed("KeyF")) physics.impulse(ctx.sceneObject("main", "hanging")!, [90000, 0, 0]);
    if (ctx.input.keyPressed("KeyX")) { const gone = pieces.pop()!; ctx.destroy(gone.ground); physics.drop(gone.name); }
    if (ctx.input.keyPressed("KeyC")) then = tick, saved = ctx.capture([Transform], [Transform, Collider, Body, Character, Vehicle, Wheel, Joint, Soft], { packages: true });
    // The same through a file: another run goes on from it.
    if (ctx.input.keyPressed("KeyS")) ctx.files.write("state.json", JSON.stringify({ then, saved }));
    if (ctx.input.keyPressed("KeyO")) reading = ctx.files.readText("state.json");
    if (reading?.state === "done") ({ then, saved } = JSON.parse(reading.value)), reading = undefined, clock = then, ctx.restore(saved!, { replace: [Transform] });
    if (ctx.input.keyPressed("KeyV")) clock = then, ctx.restore(saved!, { replace: [Transform] });
  },
});
defineSystem({
  name: "tell", phase: "PostGame", reads: [Transform, Character, Vehicle, Joint, JointBroke, Wheel, Body], writes: [],
  run(ctx) {
    for (const { joint } of ctx.events(JointBroke)) broke += joint === ctx.sceneObject("main", "hanging") ? 1 : 100;
    if (ctx.input.keyDown("KeyD")) physics.draw(ctx);
    if (ctx.input.keyDown("KeyL")) {
      // Every bit of where everything is, whatever the order of the entities.
      let sum = 0n;
      ctx.query([Transform], (q) => {
        const bits = [q.Transform.position, q.Transform.rotation].map((a) => new Uint32Array(a.slice().buffer));
        for (let i = 0; i < q.count; ++i) {
          let h = 0xcbf29ce484222325n;
          for (const [a, width] of [[bits[0]!, 3], [bits[1]!, 4]] as const)
            for (let k = 0; k < width; ++k) h = BigInt.asUintN(64, (h ^ BigInt(a[i * width + k]!)) * 0x100000001b3n);
          sum = BigInt.asUintN(64, sum + h);
        }
      });
      console.log(`trace ${clock} ${sum.toString(16)}`);
    }
    if (!ctx.input.keyPressed("KeyT")) return;
    const at = (name: string) => ctx.get(ctx.sceneObject("main", name)!, Transform)!.position;
    const wheel = ctx.get(ctx.sceneObject("main", "car/fl") ?? ctx.sceneObject("main", "fl")!, Wheel)!;
    console.log("told " + JSON.stringify({
      tick: Number(ctx.tick), bridge: at("plank3"), hanging: at("hanging"), broke, fan: ctx.get(ctx.sceneObject("main", "fan")!, Body)!.spin, piston: at("piston"),
      walker: at("walker"), grounded: ctx.get(ctx.sceneObject("main", "walker")!, Character)!.grounded, crate: at("crate"),
      car: at("car"), speed: ctx.get(ctx.sceneObject("main", "car")!, Vehicle)!.speed, gear: ctx.get(ctx.sceneObject("main", "car")!, Vehicle)!.gear, wheel: [wheel.grounded, wheel.turning],
    }));
  },
});
