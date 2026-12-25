// A hero that the physics moves by the way of its clips, on a slope with both feet on the ground, with a sword, a state machine and a fall; and going back.
import { Bone, MeshInstance, Pose, Quat, Transform, asset, defineAsset, defineScene, defineSystem, gen, geometry, type EntityId, type StepContext, type WorldState } from "@haniya/engine";
import { Animator, Drives, anim } from "@haniya/animation-gltf";
import { Body, Character, Collider, Joint, physics } from "@haniya/physics-jolt";
import { State, defineStates } from "./states";
import { dollOf, fall, rise } from "./ragdoll";

const hero = defineAsset("hero", () => asset.model("assets/walker.glb"));
const sword = defineAsset("sword", () => gen.box({ width: 0.04, height: 0.9, depth: 0.02 }));
const lean = 0.35, slope: [number, number, number, number] = [Math.sin(-lean / 2), 0, 0, Math.cos(lean / 2)];
const paint = (r: number, g: number, b: number) => ({ baseColor: [r, g, b, 1] as [number, number, number, number], roughness: 0.9 });

defineScene("main", (s) => {
  s.add("ground", { mesh: gen.box({ width: 30, height: 1, depth: 30 }), material: paint(0.25, 0.3, 0.25), position: [0, -0.5, 0] }).with(Collider);
  s.add("slope", { mesh: gen.box({ width: 4, height: 1, depth: 8 }), material: paint(0.3, 0.28, 0.4), position: [0, 0.6, 6], rotation: slope }).with(Collider);
  s.add("ball", { mesh: gen.sphere({ radius: 0.12 }), material: paint(0.9, 0.3, 0.1), position: [2.45, 1.5, 0.35] });
  // A model of the scene that the code brings to life.
  s.add("hero", { model: hero });
  s.add("sword", { model: sword, material: paint(0.7, 0.75, 0.8) });
  s.add("guard", { model: hero, position: [2, 0, 0] });
  s.add("sun", { light: { kind: "directional", intensity: 2, castShadows: true }, rotation: Quat.fromEuler(-0.9, 0.6, 0) });
  s.add("eye", { lens: { fovY: 0.75 }, position: [6.5, 2.2, 6.5], rotation: Quat.fromEuler(-0.12, 0.9, 0) });
});

const moves = defineStates<{ go: boolean }>({
  stand: { play: "Idle", next: (c) => c.go && "walk" },
  walk: { play: () => ({ Idle: 0, Walk: 1 }), next: (c, now) => !c.go && now.time > 0.2 && "stand" },
}, "stand");

const named = (ctx: StepContext, name: string): EntityId => ctx.sceneObject("main", name)!;
let kept: WorldState | undefined, clock = 0, then = 0, reading: ReturnType<StepContext["files"]["readText"]> | undefined;
defineSystem({
  name: "play", reads: [MeshInstance], writes: [Transform, State, Character, Body, Collider, Joint, Drives, Animator, Pose, Bone],
  run(ctx) {
    const who = named(ctx, "hero"), guard = named(ctx, "guard"), tick = clock++;
    if (ctx.tick === 0n) {
      anim.add(ctx, who, hero, { play: "Idle", motion: "Root" });
      ctx.add(who, State), ctx.add(who, Character, { radius: 0.25 });
      anim.add(ctx, guard, "hero", { play: "Idle" });
      anim.attach(ctx, named(ctx, "sword"), who, hero, "Hand.R", { position: [0, 0.05, 0.3], rotation: Quat.fromEuler(Math.PI / 2, 0, 0) });
      return;
    }
    if (ctx.input.keyPressed("KeyC")) then = tick, kept = ctx.capture([Transform], [Transform, Animator, Pose, Bone, State, Character, Body, Collider, Joint, Drives], { packages: true });
    if (ctx.input.keyPressed("KeyS")) ctx.files.write("state.json", JSON.stringify({ then, kept }));
    if (ctx.input.keyPressed("KeyO")) reading = ctx.files.readText("state.json");
    if (reading?.state === "done") ({ then, kept } = JSON.parse(reading.value)), reading = undefined, clock = then, ctx.restore(kept!, { replace: [Transform] });
    if (ctx.input.keyPressed("KeyV")) clock = then, ctx.restore(kept!, { replace: [Transform] });
    if (!dollOf(ctx, who).length) {
      moves.run(ctx, who, { go: tick > 20 && tick < 175 });
      const { move } = anim.motion(ctx, who);
      ctx.set(who, Character, { velocity: [move[0] / ctx.dt, ctx.get(who, Character)!.velocity[1], move[2] / ctx.dt] });
    }
    anim.reach(guard, "Hand.L", [2.45, 1.5, 0.35], { pole: [3, 0.8, -0.5] });
    anim.look(guard, ["Neck", "Head"], [2.45, 1.5, 0.35]);
    if (tick === 215) fall(ctx, who, undefined, [0, 0, 1]);
    if (tick >= 330) rise(ctx, who, 0.3);
  },
});
defineSystem({
  name: "feet", phase: "PostGame", before: ["animation.update"], reads: [MeshInstance, Character, Transform, Drives], writes: [],
  run(ctx) {
    const who = named(ctx, "hero");
    if (!ctx.get(who, Character)?.grounded || dollOf(ctx, who).length) return anim.lift(who);
    anim.feet(ctx, who, { feet: ["Foot.L", "Foot.R"], hips: "Hips", ground: (from, distance) => physics.raycast(from, [0, -1, 0], distance, { except: who }) });
  },
});
defineSystem({
  name: "tell", phase: "PostGame", after: ["animation.update"], reads: [Transform, Character, State, Animator, Pose], writes: [],
  run(ctx) {
    const who = named(ctx, "hero"), guard = named(ctx, "guard"), blade = named(ctx, "sword");
    if (ctx.input.keyDown("KeyL")) {
      // Every bit of where everything is and of the poses, whatever the order of the entities.
      let sum = 0n;
      const add = (all: Float32Array): void => {
        let h = 0xcbf29ce484222325n;
        for (const bits of new Uint32Array(all.slice().buffer)) h = BigInt.asUintN(64, (h ^ BigInt(bits)) * 0x100000001b3n);
        sum = BigInt.asUintN(64, sum + h);
      };
      ctx.query([Transform], ({ count, Transform: { position, rotation } }) => {
        for (let i = 0; i < count; ++i) add(Float32Array.of(...position.subarray(i * 3, i * 3 + 3), ...rotation.subarray(i * 4, i * 4 + 4)));
      });
      for (const e of [who, guard]) add(Float32Array.from(ctx.get(e, Pose)!.joints));
      console.log(`trace ${clock} ${sum.toString(16)}`);
    }
    if (ctx.input.keyPressed("KeyT")) {
      const at = (e: EntityId, n: string) => anim.joint(ctx, e, n).position, below = (p: readonly number[]) => physics.raycast([p[0]!, p[1]! + 0.5, p[2]!], [0, -1, 0], 3, { except: who })?.point[1] ?? 0;
      const feet = ["Foot.L", "Foot.R"].map((n) => at(who, n));
      console.log("told " + JSON.stringify({ tick: clock, at: ctx.get(who, Transform)!.position, grounded: ctx.get(who, Character)!.grounded, state: ctx.get(who, State), feet, below: feet.map(below), hips: at(who, "Hips"), head: at(who, "Head"),
        hand: at(who, "Hand.R"), sword: ctx.worldMatrix(blade).slice(12, 15), reach: at(guard, "Hand.L"), playing: anim.state(who).playing }));
    }
  },
});
