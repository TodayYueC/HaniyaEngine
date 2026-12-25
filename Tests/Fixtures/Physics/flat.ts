// 2D: a pyramid, a seesaw, a car on a hilly line, one-way platforms, a runner, outlines, a sensor, a rope that breaks, and going back.
import { MeshInstance, Quat, Transform, defineAsset, defineScene, defineSystem, gen, geometry, type StepContext, type WorldState } from "@haniya/engine";
import { Body, Collider, Contact, Joint, JointBroke, physics } from "@haniya/physics-box2d";

// 20 units are a metre, as in a game with pixels.
physics.configure({ unitsPerMetre: 20, layers: ["ghost"], apart: [["ghost", "default"]] });
const color = (r: number, g: number, b: number) => ({ baseColor: [r, g, b, 1] as [number, number, number, number], mode: "unlit" as const });
const quad = (width: number, height: number) => gen.box({ width, height, depth: 2 });
const disc = (radius: number) => gen.cylinder({ radiusTop: radius, radiusBottom: radius, height: 2, segments: 24 });

const hills: [number, number][] = [];
for (let x = 400; x >= -400; x -= 10) hills.push([x, x < 60 ? 0 : Math.sin((x - 60) / 30) * 12 - 0]);
physics.putLine("hills", hills);
const star: [number, number][] = Array.from({ length: 10 }, (_, i) => [Math.cos(i * Math.PI / 5) * (i % 2 ? 8 : 20), Math.sin(i * Math.PI / 5) * (i % 2 ? 8 : 20)]);
physics.putOutline("star", star);

// Computed while the game is built, and read by the game.
const table = defineAsset("table", () => gen.data({ bytes: Float32Array.from({ length: 1000 }, (_, i) => Math.sqrt(i)), type: "roots" }));

defineScene("main", (s) => {
  s.add("ground").with(Collider, { baked: "hills", friction: 0.8 });
  for (let row = 0; row < 8; ++row)
    for (let i = 0; i < 8 - row; ++i) s.add(`box${row}_${i}`, { mesh: quad(16, 16), material: color(0.8, 0.5, 0.2), position: [-300 + i * 17 + row * 8.5, 8 + row * 16, 0] }).with(Collider).with(Body);
  s.add("star", { mesh: gen.extrude({ rings: [star], depth: 2 }), material: color(1, 0.8, 0.2), position: [-120, 60, 0] }).with(Collider, { baked: "star", bounce: 0.3 }).with(Body);
  s.add("fromMesh", { mesh: gen.extrude({ rings: [star], depth: 2 }), material: color(0.9, 0.4, 0.2), position: [-70, 60, 0] }).with(Collider, { shape: "mesh" }).with(Body);
  const plank = s.add("seesaw", { mesh: quad(80, 4), material: color(0.5, 0.6, 0.7), position: [0, 20, 0] }).with(Collider).with(Body);
  plank.with(Joint, { kind: "hinge", min: -0.4, max: 0.4 });
  s.add("weight", { mesh: disc(6), material: color(0.6, 0.6, 0.9), position: [30, 60, 0], rotation: Quat.fromEuler(Math.PI / 2, 0, 0) }).with(Collider, { shape: "circle", size: [12, 12], density: 5 }).with(Body);
  const car = s.add("car", { mesh: quad(40, 10), material: color(0.9, 0.2, 0.2), position: [80, 30, 0] }).with(Collider, { size: [40, 10] }).with(Body);
  for (const x of [-14, 14]) s.add(`wheel${x}`, { mesh: disc(7), material: color(0.1, 0.1, 0.1), position: [80 + x, 22, 0], rotation: Quat.fromEuler(Math.PI / 2, 0, 0) })
    .with(Collider, { shape: "circle", size: [14, 14], friction: 1.5 }).with(Body).with(Joint, { kind: "wheel", to: car, motor: "speed", target: -8, strength: 4000, min: -4, max: 4, spring: 4, springDamping: 0.7 });
  s.add("platform", { mesh: quad(60, 4), material: color(0.4, 0.8, 0.5), position: [-40, 90, 0] }).with(Collider, { oneWay: true });
  s.add("riser", { mesh: quad(10, 10), material: color(0.4, 0.9, 0.9), position: [-50, 60, 0] }).with(Collider).with(Body, { velocity: [0, 170], turns: false });
  s.add("runner", { mesh: gen.capsule({ radius: 6, height: 16 }), material: color(0.9, 0.9, 0.9), position: [-380, 14, 0] }).with(Collider, { shape: "capsule", size: [12, 28] }).with(Body, { kind: "kinematic" });
  s.add("ghost", { mesh: quad(12, 12), material: color(0.5, 0.5, 0.9), position: [-20, 200, 0] }).with(Collider, { layer: "ghost" }).with(Body);
  s.add("zone", { position: [-120, 20, 0] }).with(Collider, { sensor: true, size: [40, 40] });
  s.add("swing", { mesh: quad(10, 10), material: color(0.8, 0.8, 0.3), position: [40, 100, 0] }).with(Collider).with(Body).with(Joint, { kind: "distance", toAnchor: [0, 140], breaks: 100 });
  s.add("eye", { lens: { orthographic: true, height: 300 }, position: [-60, 90, 50] });
});

let clock = 0, then = 0, saved: WorldState | undefined, speed = 0, savedSpeed = 0, entered = 0, left = 0, broke = 0, stood = 0;
defineSystem({
  name: "play", reads: [Collider], writes: [Transform, Body, Joint, Collider, MeshInstance],
  run(ctx: StepContext) {
    const tick = clock++, runner = ctx.sceneObject("main", "runner")!, { position } = ctx.get(runner, Transform)!;
    // Before anything else, as this step runs again after going back. The change was made in the same step.
    if (ctx.input.keyPressed("KeyC")) {
      ctx.set(ctx.sceneObject("main", "fromMesh")!, Body, { velocity: [30, 50] });
      then = tick, savedSpeed = speed, saved = ctx.capture([Transform], [Transform, Collider, Body, Joint], { packages: true });
    }
    speed -= 9.81 * 20 * ctx.dt;
    const step = physics.slide([12, 28], [position[0], position[1]], [60 * ctx.dt, speed * ctx.dt], { except: runner });
    if (step.ground !== null) speed = tick % 60 === 0 ? 100 : 0, ++stood;
    ctx.set(runner, Transform, { position: [...step.position, 0] });
    if (tick === 5) {
      const id = ctx.spawn();
      ctx.add(id, Transform, { position: [-200, 180, 0] });
      ctx.add(id, MeshInstance, { mesh: ctx.createMesh(geometry.box({ width: 20, height: 20, depth: 2 })), materials: [ctx.createMaterial({ baseColor: [1, 0, 1, 1] })] });
      ctx.add(id, Collider, { size: [20, 20] });
      ctx.add(id, Body, { velocity: [-60, 0] });
    }
    if (ctx.input.keyPressed("KeyF")) physics.impulse(ctx.sceneObject("main", "swing")!, [400, 0]);
    if (ctx.input.keyPressed("KeyS")) ctx.files.write("flat.json", JSON.stringify({ then, saved, savedSpeed }));
    if (ctx.input.keyPressed("KeyO")) reading = ctx.files.readText("flat.json");
    if (reading?.state === "done") ({ then, saved, savedSpeed } = JSON.parse(reading.value)), reading = undefined, clock = then, speed = savedSpeed, ctx.restore(saved!, { replace: [Transform] });
    if (ctx.input.keyPressed("KeyV")) clock = then, speed = savedSpeed, ctx.restore(saved!, { replace: [Transform] });
  },
});
let reading: ReturnType<StepContext["files"]["readText"]> | undefined;
defineSystem({
  name: "tell", phase: "PostGame", reads: [Transform, Joint, JointBroke, Contact, Body], writes: [],
  run(ctx) {
    for (const hit of ctx.events(Contact)) if (hit.sensor) hit.begins ? ++entered : ++left;
    for (const _ of ctx.events(JointBroke)) ++broke;
    if (ctx.input.keyDown("KeyD")) physics.draw(ctx);
    if (ctx.input.keyDown("KeyL")) {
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
    const at = (name: string) => ctx.get(ctx.sceneObject("main", name)!, Transform)!.position.slice(0, 2);
    const down = physics.raycast([-300 + 3 * 17, 300], [0, -1], 500)!, all = physics.raycastAll([-320, 8], [1, 0], 200);
    console.log("told " + JSON.stringify({
      top: at("box7_0"), star: at("star"), fromMesh: at("fromMesh"), seesaw: ctx.get(ctx.sceneObject("main", "seesaw")!, Joint)!.at, car: at("car"), riser: at("riser"), runner: at("runner"), ghost: at("ghost"),
      root: new Float32Array(ctx.readData(table).buffer)[144], swing: at("swing"), entered, left, broke, stood, down: [down.distance, ...down.normal], all: all.length, box: physics.overlap({ box: [30, 10] }, [-300, 8]).length,
      sweep: physics.sweep({ circle: 5 }, [-120, 300], [0, -1], 500)?.distance, contacts: physics.contacts(ctx.sceneObject("main", "box0_1")!).length,
    }));
  },
});
