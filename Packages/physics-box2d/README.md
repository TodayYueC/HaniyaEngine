# @haniya/physics-box2d

2D physics by [Box2D](https://box2d.org) on the plane of x and y: bodies, joints, rays, platforms to jump through, outlines of any form, and steps of a character. z and how things lean out of the plane stay as the game sets them. For 3D take `@haniya/physics-jolt`; both work alike, and a game may use both.

```json
"packages": { "@haniya/physics-box2d": "^1.0" }
```

```ts
import { defineScene, gen } from "@haniya/engine";
import { Body, Collider, physics } from "@haniya/physics-box2d";

physics.configure({ unitsPerMetre: 32 });   // sprites of 64 units are people of two metres

defineScene("main", (s) => {
  s.add("floor", { mesh: gen.box({ width: 800, height: 32, depth: 1 }), position: [0, -16, 0] }).with(Collider);
  s.add("crate", { mesh: gen.box({ width: 32, height: 32, depth: 1 }), position: [0, 200, 0] }).with(Collider).with(Body);
  s.add("ledge", { mesh: gen.box({ width: 120, height: 8, depth: 1 }), position: [150, 90, 0] }).with(Collider, { oneWay: true });
});
```

Every field is explained in `src/components.ts`, which also shows up in the editor.

## Units

Places, speeds and gravity are in the units of the game. `unitsPerMetre` says how many of them are a metre. Set it: Box2D is made for things of 0.1 to 10 metres, and a crate of 32 metres would seem to fall in slow motion. Gravity is 9.81 metres downwards unless `gravity` says otherwise; for a view from above set `[0, 0]`.

## Shapes

- `box`, `circle` and `capsule`; `size: [0, 0]` fits them to what the entity shows. `hull` and `mesh` take the outline of what it shows, `mesh` with its hollows.
- `physics.putOutline(name, points)` makes a shape for `Collider.baked` from any outline that does not cross itself. `physics.putLine(name, points, closed)` makes ground without inner corners, so that nothing catches where two pieces meet. It is solid from one side, the left as it goes: ground runs from right to left.
- `oneWay` holds only what comes from above. `sensor` only notices.
- For tile maps put one line around each connected piece of ground instead of a box for every tile.

## A character

The speed belongs to the script, and `physics.slide` finds where the capsule gets to:

```ts
const step = physics.slide([20, 56], [x, y], [vx * ctx.dt, vy * ctx.dt], { except: hero });
if (step.ground !== null) vy = jump ? 380 : 0; else vy -= 900 * ctx.dt;
ctx.set(hero, Transform, { position: [...step.position, 0] });
```

Give the hero a `Collider` and a `kinematic` `Body` as well, so that others bump into them and sensors notice them. A `Body` with `turns: false` that is pushed by `impulse` works too, and is moved by everything around it.

## Scripts, seeing, saving

- What the game changes is taken over in the next physics, between the phases `PreGame` and `PostGame`; `Contact` and `JointBroke` events and the new places are there afterwards.
- `physics.impulse`, `force`, `twist` and `torque` push. `raycast`, `raycastAll`, `raycasts`, `sweep`, `sweepAll`, `overlap` and `contacts` look around, with `{ layers, except, sensors, still }`.
- `physics.draw(ctx)` draws all shapes over captures and the preview. `haniya v2` answers `{ "op": "package", "name": "@haniya/physics-box2d", "question": … }` with `penetrations`, `entity` or `ray`, or without a question with counts and milliseconds.
- `ctx.capture(…, { packages: true })` with `Transform` and every physics component that the game uses takes the whole simulation. After `ctx.restore` it goes on to the bit as it would have, also from a file in another run. Outlines and lines that were put must be put again before that in another run.

## Good to know

- Four steps of the simulation run in a step of the game; `steps` changes that. `threads` helps from some thousand bodies on and never changes the result.
- Measured on one core of a desktop processor: 5,000 boxes that fall and pile up take 2 to 4 ms a step.
