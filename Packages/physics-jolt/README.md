# @haniya/physics-jolt

3D physics by [Jolt](https://github.com/jrouwe/JoltPhysics): bodies, joints, characters, vehicles, cloth and soft bodies, rays, and collision shapes that are made while the game is built. Metres, kilograms, seconds and radians; y is up. For 2D take `@haniya/physics-box2d`.

```json
"packages": { "@haniya/physics-jolt": "^1.0" }
```

```ts
import { defineScene, gen } from "@haniya/engine";
import { Body, Collider, Joint, physics } from "@haniya/physics-jolt";

physics.configure({ layers: ["debris"], apart: [["debris", "debris"]] });

defineScene("main", (s) => {
  s.add("floor", { mesh: gen.box({ width: 40, height: 1, depth: 40 }), position: [0, -0.5, 0] }).with(Collider);   // stays
  s.add("crate", { mesh: gen.box(), position: [0, 5, 0] }).with(Collider, { density: 600 }).with(Body);              // falls
  const post = s.add("post", { mesh: gen.box({ width: 0.2, height: 3, depth: 0.2 }), position: [4, 1.5, 0] }).with(Collider);
  s.add("door", { mesh: gen.box({ width: 1, height: 2, depth: 0.1 }), position: [4.6, 1.2, 0] })
    .with(Collider).with(Body).with(Joint, { kind: "hinge", to: post, anchor: [-0.6, 0, 0], min: -1.5, max: 1.5 });
});
```

Every field is explained in `src/components.ts`, which also shows up in the editor. In short:

| Component | What it does |
| --- | --- |
| `Collider` | A shape that others bump into. At or below an entity with a `Body` it is a part of that body; otherwise it stands still, though a script may move it |
| `Body` | Moves by physics (`dynamic`), or is moved by the script and pushes others (`kinematic`) |
| `Joint` | Holds a body to another one or to the world: `fixed`, `point`, `distance`, `hinge`, `slider`, `cone`, `swingTwist`, `sixDof`, `gear`, `pulley`; with motors, limits, springs and a force that breaks it |
| `Character` | A capsule that walks, climbs steps, slides down what is too steep, rides on what moves and pushes things |
| `Vehicle`, `Wheel` | Cars, bikes and tracks, with engine, gears and suspension |
| `Soft` | Bends the mesh of its entity: cloth that is pinned somewhere, or a body with gas inside |

## Shapes

- `size: [0, 0, 0]` fits the shape to what the entity and those below it show, whether that was generated, imported or made while the game runs. Children with a `Collider` of their own, wheels and soft bodies do not count.
- `hull` is the convex hull and good for almost everything that moves. `mesh` takes every triangle and is for what stays.
- **Made while the game is built**: `gen.collision(model, { kind: "parts" })` splits a hollow model into convex parts, so that a ball falls through a moving ring; `kind: "mesh"` and `"hull"` spare the work at the start of the game. `parts` is how many at most, `detail` how closely it looks and `corners` how many corners a part has.

  ```ts
  const ring = defineAsset("ring", gen.torus({ radius: 1, tube: 0.3 }));
  defineAsset("ring shape", gen.collision(ring, { kind: "parts", parts: 16 }));
  s.add("ring", { model: ring }).with(Collider, { baked: "ring shape" }).with(Body);
  ```
- **Made while the game runs**: `physics.putMesh`, `putHull` and `putHeights` give a shape a name for `Collider.baked`. The same name again replaces it everywhere, `physics.drop` forgets it. For endless land put a piece for every chunk that comes and destroy the entity of every chunk that goes.
- A mesh that is changed by `ctx.updateMesh` changes the shapes that were fitted to it, too. That is dear for large ones; put a simpler shape instead.

## Scripts

- Change `Body.velocity`, `Transform` and every other field whenever you like; what the game changed is taken over in the next physics, and the results are there afterwards. Physics runs between the phases `PreGame` and `PostGame`: decide in the first, look at `Contact` events and results in the second.
- `physics.impulse`, `force`, `twist` and `torque` push. `physics.raycast`, `raycastAll`, `raycasts` (many at once), `sweep`, `overlap` and `contacts` look around; all take `{ layers, except, sensors, still }`.
- `Contact` tells what began and stopped to touch, `JointBroke` what was torn apart. A `Collider` with `sensor` stops nothing and only tells; without a `Body` it sees what moves, not what stands still.
- **Characters**: set `Character.velocity` each step, keeping its y to fall and setting it above 0 to jump. Change `height` to crouch; `tall` stays low until there is room to stand up.
- **Ragdolls**: a `Body` for every part, held by `swingTwist` joints. With `motor: "place"` and `targetTurn` it tries to keep a pose, so animation and physics blend.
- Limits, targets and speeds of a joint are those of its own body as seen from the other one.

## Seeing what happens

- `physics.draw(ctx, { around, radius })` draws all shapes over captures and the preview.
- `haniya v2`: `{ "op": "package", "name": "@haniya/physics-jolt", "question": { "penetrations": 0.03 } }` lists what is deeper in something than that, which a settled scene has none of; `{ "entity": … }` tells what touches an entity and `{ "ray": { "from", "direction" } }` what a ray meets. Without a question it counts bodies, joints, contacts and milliseconds.

## Saving and going back

`ctx.capture([Transform], [Transform, Collider, Body, …], { packages: true })` takes the whole simulation, and after `ctx.restore` everything goes on to the bit as it would have, also from a file in another run on any computer with the same build. Name every physics component that your game uses among the components.

- The step in which `ctx.restore` was called still ends as usual; the restored world moves from the next step on.
- Shapes made with `put…` are not in there: put them again before restoring in another run. Meshes that a script made are not either, so give things that were spawned with such a mesh a `size`.
- When the world is not as it was saved (another map, components that were left out), bodies start again from their components, and a line in the log says so.

## Good to know

- `physics.configure({ steps: 2 })` or more makes high towers, heavy things on light ones and long chains firmer. At one step a loose tower of ten boxes may sway for a while before it rests.
- `threads` helps from some thousand bodies on. The result is the same with any number.
- Room for 65,536 bodies and as many contacts is set aside; `limits` raises it, and the error names the setting.
- Measured on one core of a desktop processor: 5,000 boxes that fall and pile up take 7 to 13 ms a step, with 8 threads 3 to 4; what sleeps costs almost nothing.
