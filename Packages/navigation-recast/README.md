# @haniya/navigation-recast

Finds ways in 3D, and lets hundreds walk on them. A navigation mesh is made from what the world shows and follows it: doors close, bridges fall, land is made while the game runs.

```ts
import { defineScene, defineSystem, gen } from "@haniya/engine";
import { Agent, Block, Ground, nav } from "@haniya/navigation-recast";

nav.mesh("people", { radius: 0.4, height: 1.8 });          // At the top level of a file, once for every size of walkers.

defineScene("main", (s) => {
  s.add("yard", { mesh: gen.box({ width: 40, height: 1, depth: 40 }), position: [0, -0.5, 0] }).with(Ground);
  s.add("door", { mesh: gen.box({ width: 2, height: 2.5, depth: 0.2 }), position: [0, 1.25, 0] }).with(Block, { size: [2, 2.5, 0.2] });
  s.add("guard", { mesh: gen.capsule({ radius: 0.4, height: 1 }), position: [0, 0, 8] }).with(Agent, { speed: 3 });
});
defineSystem({ name: "send", reads: [], writes: [Agent], run(ctx) {
  if (ctx.tick === 0n) nav.go(ctx, ctx.sceneObject("main", "guard")!, [0, 0, -8]);
} });
```

| Component | |
| --- | --- |
| `Ground` | What the entity and those below it show is walked on where it is flat enough, and in the way where it is not. `area` names the kind of ground, `solid` is for what nobody stands on |
| `Block` | A `box` or `cylinder` that is in the way, for doors, crates and what else moves; with an `area` it is ground of another kind instead, such as a pond |
| `Link` | From one place to another without ground: a jump, a ladder, a teleporter |
| `Agent` | Walks where `nav.go` sends it, around the others |

The place of an `Agent` is where its feet are; hang the model below it when its middle is somewhere else.

## Ways

- `nav.path(from, to)` gives `points`, `length`, the `links` on it, and `complete`: false when it ends as close as one can get. It is `null` when there is no ground near one of the places; `reach` says how near.
- `nav.valid(way)` is false as soon as any part of the way was made anew or taken away. Ask again then. A way that was kept over a `ctx.restore` is not valid either.
- `nav.nearest`, `nav.walkTo` (straight on until a wall), `nav.wall` (the nearest edge) and `nav.random` tell more about the ground.
- **What ground costs**: `nav.filter("guard", { water: 5, lava: Infinity })`, then `{ filter: "guard" }` for a question and `Agent.filter` for a walker. A key for a door: give the door an `area` and let it cost `Infinity` for those who have none.

## Walkers

- `Arrived` comes at the end; with `reached: false` it could not get closer. Where many go to one place, those who come up to one that is there are there as well.
- `Crossing` comes when one starts on a `Link`, with both ends and how long it takes, to play the right clip. The library moves it along a straight line; bend the way of the model below it for a jump.
- With a `Character` of a physics package: `Agent` with `moves: false`, and in your own system `ctx.set(e, Character, { velocity: [v[0], now[1], v[2]] })`, where `v` is the `velocity` of the `Agent` and `now` that of the `Character`. An `Agent` that is never sent anywhere, on the player for example, makes the others walk around it.
- `nav.agent(e)` tells what one is doing and where it goes next. A walker whose way was closed looks for another one by itself.

## Ground that changes

- A mesh consists of pieces, 64 cells of 0.15 metres along the side at first. When something moves, only the pieces below it are made anew, on other processor cores, and come into the mesh a few steps later: the same number of steps on every computer, so that recordings and games over the network stay the same. `nav.configure({ pieces, delay })` changes it, and `nav.settle()` waits for all of them, behind a loading screen for example.
- `nav.put(name, positions, indices)` and `nav.putHeights` take land that a script made; `nav.drop(name)` takes it away. For endless land put a piece for every chunk that comes and drop that of every chunk that goes.
- `Ground` is for what mostly stays. For what moves all the time use `Block`, which costs much less, or nothing at all where an `Agent` does.
- **Large worlds**: `gen.navmesh(model, { radius: 0.4 })` makes the mesh of a model that stands at the origin while the game is built, and the game starts with it at once. Blocks, links and more ground can come on top of it. Leave `Ground` off that model.

  ```ts
  defineAsset("land.nav", () => gen.navmesh(land, { radius: 0.4, height: 1.8 }));
  nav.mesh("people", { baked: "land.nav" });
  ```

## Settings of a mesh

`radius`, `height`, `climb` and `slope` are those of the walkers. `cell` is how finely the ground is measured: a third to a half of the radius is a good size, and half of it is four times the work. Give large creatures a mesh of their own.

## Seeing what happens

- `nav.draw(ctx, { around, radius })` draws the mesh over captures and the preview: light lines where the ground ends, orange ones for links, yellow ones where walkers go.
- `haniya v2`: `{ "op": "package", "name": "@haniya/navigation-recast", "question": { "path": { "from": [0, 0, 8], "to": [0, 0, -8] } } }` tells a way, `{ "entity": … }` what a walker does, and without a question how large the meshes are and what waits.

## Saving and going back

`ctx.capture(…, { packages: true })` takes the meshes, the walkers and the land that was put. After `ctx.restore` everything goes on to the bit as it would have, also from a file in another run. Name `Agent`, `Ground`, `Block` and `Link` among the components. Meshes that a script made with `ctx.createMesh` are not in there, so what was spawned with one is no ground in another run; use `nav.put` for it.

## Good to know

- Measured on a desktop processor with 24 threads: 1,000 walkers over open land take 1 ms a step, packed closely 3 ms. The mesh of 300 x 300 metres with 10,000 boxes on it is made in 0.2 seconds.
- Over ground that was measured while the game was built and then changed by a `Block`, places may be up to one `rise` (0.1 metres) above it, in the pieces that the `Block` touches.
- Many ways that lead across the whole world are dear when there is no way: all that can be reached is looked through first. Send walkers to places that `nav.nearest` found.
