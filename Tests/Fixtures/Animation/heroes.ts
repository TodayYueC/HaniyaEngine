// The same character from three formats, one that only code made, and one with other proportions and names that walks as they do.
import { MeshInstance, Quat, Transform, asset, defineAsset, defineScene, defineSystem, gen, geometry, type ContentNode, type EntityId, type JointDesc } from "@haniya/engine";
import { Ended, Mark, anim, clipFrom, placesOf, weightsFor } from "@haniya/animation-gltf";

const files = { glb: defineAsset("walker.glb", () => asset.model("assets/walker.glb")), fbx: defineAsset("walker.fbx", () => asset.model("assets/walker.fbx")), dae: defineAsset("walker.dae", () => asset.model("assets/walker.dae")) };

// Bones of a stocky robot, named as another program would.
const robot: JointDesc[] = [
  { name: "pelvis", position: [0, 0.7, 0] },
  { name: "spine_01", parent: "pelvis", position: [0, 0.3, 0] },
  { name: "head", parent: "spine_01", position: [0, 0.45, 0] },
  ...(["l", "r"] as const).flatMap((side): JointDesc[] => {
    const x = side === "l" ? 1 : -1;
    return [
      { name: `thigh_${side}`, parent: "pelvis", position: [0.18 * x, -0.05, 0] }, { name: `calf_${side}`, parent: `thigh_${side}`, position: [0, -0.3, 0.02] },
      { name: `foot_${side}`, parent: `calf_${side}`, position: [0, -0.28, -0.02] },
      // Arms held out, where the other character lets them hang.
      { name: `upperarm_${side}`, parent: "spine_01", position: [0.3 * x, 0.3, 0] }, { name: `lowerarm_${side}`, parent: `upperarm_${side}`, position: [0.3 * x, 0, 0] },
      { name: `hand_${side}`, parent: `lowerarm_${side}`, position: [0.28 * x, 0, 0] },
    ];
  }),
];
const joined = (): ReturnType<typeof geometry.box> => {
  const at = Object.fromEntries(placesOf(robot).map((p, i) => [robot[i]!.name, p]));
  const box = (from: string, to: readonly [number, number, number], width: number, depth: number) => {
    const a = at[from]!, mid = [(a[0] + to[0]) / 2, (a[1] + to[1]) / 2, (a[2] + to[2]) / 2] as const, long = Math.hypot(to[0] - a[0], to[1] - a[1], to[2] - a[2]);
    return geometry.transform(geometry.box({ width, height: long, depth }), { position: [...mid], rotation: Quat.fromTo([0, 1, 0], [to[0] - a[0], to[1] - a[1], to[2] - a[2]]) });
  };
  const up = (name: string, y: number) => [at[name]![0], at[name]![1] + y, at[name]![2]] as const;
  return geometry.merge([
    box("pelvis", up("pelvis", 0.65), 0.42, 0.28), box("head", up("head", 0.3), 0.3, 0.28),
    ...["l", "r"].flatMap((s) => [box(`thigh_${s}`, at[`calf_${s}`]!, 0.16, 0.18), box(`calf_${s}`, at[`foot_${s}`]!, 0.13, 0.15), geometry.transform(geometry.box({ width: 0.14, height: 0.07, depth: 0.3 }), { position: [at[`foot_${s}`]![0], 0.035, 0.05] }),
      box(`upperarm_${s}`, at[`lowerarm_${s}`]!, 0.12, 0.12), box(`lowerarm_${s}`, at[`hand_${s}`]!, 0.1, 0.1)]),
  ]);
};
const march = clipFrom("March", 1, robot, (t) => {
  const s = Math.sin(t * 2 * Math.PI), swing = (x: number) => ({ turn: Quat.fromEuler(x, 0, 0) });
  return {
    pelvis: { position: [0, 0.7 - 0.03 * Math.abs(s), 1.0 * t] }, thigh_l: swing(-0.6 * s), thigh_r: swing(0.6 * s), calf_l: swing(0.5 + 0.4 * Math.cos(t * 2 * Math.PI)), calf_r: swing(0.5 - 0.4 * Math.cos(t * 2 * Math.PI)),
    upperarm_l: { turn: Quat.multiply(Quat.fromAxisAngle([0, 0, 1], -1.3), Quat.fromAxisAngle([0, 1, 0], -0.5 * s)) }, upperarm_r: { turn: Quat.multiply(Quat.fromAxisAngle([0, 0, 1], 1.3), Quat.fromAxisAngle([0, 1, 0], -0.5 * s)) },
  };
});
const made = defineAsset("robot", () => {
  const shape = joined();
  return gen.rig(gen.mesh({ ...shape, skin: weightsFor(shape.positions, robot, { soft: 0.1 }) }), { joints: robot, clips: [march] });
});

defineScene("main", (s) => {
  s.add("ground", { mesh: gen.box({ width: 40, height: 1, depth: 40 }), material: { baseColor: [0.25, 0.3, 0.25, 1] }, position: [0, -0.5, 0] });
  s.add("sun", { light: { kind: "directional", intensity: 1.6, castShadows: true }, rotation: Quat.fromEuler(-0.9, 0.5, 0) });
  s.add("eye", { lens: { fovY: 0.7 }, position: [0, 1.6, 7.5], rotation: Quat.fromEuler(-0.08, 0, 0) });
});
anim.marks("Walk", { left: 0, right: 0.5 });

const heroes: Record<string, EntityId> = {};
const marks: string[] = [];
let ended = 0;
defineSystem({
  name: "heroes", reads: [MeshInstance, Mark, Ended], writes: [Transform], phase: "PreGame",
  run(ctx) {
    if (ctx.tick === 1n) {
      const place = (name: string, model: ContentNode, x: number, play: string, motion: string, clips: ContentNode[] = []): void => {
        const { root } = ctx.spawnModel(model, { position: [x, 0, 0], member: name });
        anim.add(ctx, root, model, { play, motion, clips });
        heroes[name] = root;
      };
      place("glb", files.glb, -2.4, "Walk", "Root"), place("fbx", files.fbx, -1.2, "Walk", "Root"), place("dae", files.dae, 0, "Walk", "Root");
      place("robot", made, 1.2, "March", "pelvis"), place("borrows", made, 2.6, "Walk", "pelvis", [files.glb]);
      return;
    }
    for (const e of Object.values(heroes)) anim.walk(ctx, e);
    for (const m of ctx.events(Mark)) if (m.entity === heroes["glb"]) marks.push(m.name);
    for (const e of ctx.events(Ended)) ended += e.layer;
    if (ctx.tick === 30n) anim.play(heroes["glb"]!, "Wave", { layer: 1, loop: false, fade: 0.1 }), anim.layer(heroes["glb"]!, 1, { joints: ["UpperArm.R"] });
    // Halfway between standing and walking, with the arm of a wave added to it and closed eyes.
    if (ctx.tick === 301n) {
      const e = heroes["glb"]!;
      anim.blend(e, { Idle: 1, Walk: 1 }, { fade: 0 }), anim.shapes(e, { Blink: 1 });
      anim.layer(e, 2, { additive: true }), anim.play(e, "Wave", { layer: 2, fade: 0 });
    }
    if (ctx.tick % 50n === 0n) {
      const told = Object.fromEntries(Object.entries(heroes).map(([name, e]) => {
        const at = ctx.get(e, Transform)!.position, joint = (n: string) => anim.joint(ctx, e, n).position.map((v, i) => v - at[i]!);
        const own = name === "robot" || name === "borrows";
        return [name, { at, hips: joint(own ? "pelvis" : "Hips"), left: joint(own ? "foot_l" : "Foot.L"), right: joint(own ? "foot_r" : "Foot.R"), hand: joint(own ? "hand_r" : "Hand.R"), playing: anim.state(e).playing, shapes: anim.state(e).shapes }];
      }));
      console.log("told " + JSON.stringify({ tick: Number(ctx.tick), ...told, marks, ended }));
    }
  },
});
