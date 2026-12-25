# @haniya/animation-gltf

Skeletal animation: clips that blend, layers, additive motion, root motion, events, IK, feet on uneven ground, clips of other skeletons, ragdolls.
Models come from glTF, FBX and COLLADA files or from code; all of them work the same.

```ts
import { asset, defineAsset, defineSystem } from "@haniya/engine";
import { anim } from "@haniya/animation-gltf";

const hero = defineAsset("hero", () => asset.model("assets/hero.glb"));

defineSystem({ name: "start", reads: [], writes: [], run(ctx) {
  if (ctx.tick !== 0n) return;
  const { root } = ctx.spawnModel(hero, { position: [0, 0, 0] });
  anim.add(ctx, root, hero, { play: "Idle", motion: "Root" });   // From the end of the step on it plays.
} });
```

`ctx.model(hero)` lists `clips`, `joints` and `morphs`. An object of a scene that shows a model is animated in the same way: `anim.add(ctx, ctx.sceneObject("main", "guard")!, "hero")`.

| | |
| --- | --- |
| `anim.play(e, "Run", { fade: 0.2, speed: 1, loop: true })` | Fades to a clip. The same clip again goes on, so it can be said in every step |
| `anim.blend(e, { Walk: 0.3, Run: 0.7 })` | Clips in step with each other, by their shares |
| `anim.layer(e, 1, { joints: ["Spine"] })`, `anim.play(e, "Wave", { layer: 1, loop: false })` | Part of the body does something else. The layer lets go when the clip ends, unless `hold` |
| `anim.layer(e, 2, { additive: true })` | Adds a clip to what is below, from the rest pose, or `additive: "Aim"` from the first moment of that clip |
| `anim.motion(ctx, e)`, `anim.walk(ctx, e)` | How far the clips carry the character in this step, and a step by it |
| `anim.marks("Walk", { left: 0.1, right: 0.6 })` | `Mark` events at these seconds, for footsteps and hits. `Ended` comes when a clip with `loop: false` is over |
| `anim.shapes(e, { Smile: 1 })` | Shapes of a face, over the clips |
| `anim.joint(ctx, e, "Hand.R")` | Where a joint is in the world |
| `anim.attach(ctx, sword, e, hero, "Hand.R", { position })` | Hangs something on a joint |
| `anim.reach`, `anim.look`, `anim.turn`, `anim.shift`, `anim.put` | An arm to a handle, the head to the player, anything else by hand; for one step, so say it in every step |
| `anim.feet(ctx, e, { feet: ["Foot.L", "Foot.R"], hips: "Hips" })` | Feet on slopes and stairs |
| `anim.state(e)` | What plays, with time and weight, and all that could; also `haniya v2` op `package` with `{ "entity": …, "joints": true }` |

`Animator` is a component: change `speed`, `motion` or `sources` with `ctx.set`. Pose and playing times are part of `ctx.capture(…, { packages: true })`.

- **With physics**: give the way of the clips to the character instead of `anim.walk`, and only one of both moves it:
  `const { move } = anim.motion(ctx, e); ctx.set(e, Character, { velocity: [move[0] / ctx.dt, 0, move[2] / ctx.dt] })`. Gravity stays with the physics.
- **Order**: `animation.update` runs in PostGame. Systems that call `anim.feet` or aim at what physics moved belong to PostGame with `before: ["animation.update"]`.
  Give `ground` of `anim.feet` a ray of the physics: `ground: (from, distance) => physics.raycast(from, [0, -1, 0], distance, { except: e })`.
- **Clips of others**: `anim.add(ctx, e, robot, { clips: [hero] })` lets the robot play all clips of the hero. Joints find each other by common names (`UpperLeg.L`, `mixamorig:LeftUpLeg`,
  `thigh_l`); `joints: { TheirName: "OurName" }` says the rest. Arms that rest in another way and other lengths of legs are allowed for. Keep files that only have clips
  as models too; their meshes need not be shown.
- **By code**: `gen.rig(gen.mesh({ positions, indices, skin: weightsFor(positions, joints) }), { joints, clips: [clipFrom("Nod", 1, joints, (t) => ({ Head: { turn } }))] })`.
  `gen.rig(asset.model("assets/hero.glb"), { clips })` adds clips to a model from a file.
- **State machines and ragdolls** are yours: `examples/states.ts` and `examples/ragdoll.ts` are ready to copy into `src/`. A body with `Drives { of, joint }` moves that joint.
- Models look along +z at rest, as glTF has it; `anim.look` takes another `forward`.
- What differs between computers is nothing: only sums, products and roots, so games stay in step over the network.
