# @haniya/2d-kit

Everything a 2D game shows: pictures packed together, sprites and their animations, panels, maps of tiles, light with shadows, a camera that follows, and files from Aseprite and Tiled. Bodies and collisions are in `physics-box2d`, text is part of the engine.

```json
"packages": { "@haniya/2d-kit": "^1.0" }
```

x goes to the right, y up, and what has more z is in front. A unit of the world is 16 pixels of the art unless an atlas says something else (`pixels`).

## Sprites

```ts
import { asset, defineSystem, Lens } from "@haniya/engine";
import { Camera2D, Sprite, SpriteAnimation, sprites } from "@haniya/2d-kit";

sprites.atlas("actors", {                       // At the top level of a file; packed when the game is built.
  pictures: {
    hero: { picture: asset.texture("Art/hero.png"), grid: [16, 16], pivot: [0.5, 0] },  // hero/0, hero/1 ... row by row; stands on its feet.
    coin: asset.texture("Art/coin.png"),                                              // coin
    panel: { picture: asset.texture("Art/panel.png"), border: 4 },                      // Its edges keep their size.
    dog: { aseprite: "Art/dog.json" },                                                // dog/0 ... and its tags as clips: dog/run.
  },
  clips: { "hero/run": { images: "hero", cells: "0-5", fps: 12, cues: { 2: "step", 5: "step" } }, "hero/jump": { images: "hero", cells: [8, 9], loop: false } },
});

defineSystem({ name: "start", writes: [Sprite], run(ctx) {
  if (ctx.tick > 0n) return;
  const hero = ctx.spawn();
  ctx.setTransform(hero, { position: [2, 0, 1] });
  ctx.add(hero, Sprite, { image: "hero/0" });
  ctx.add(hero, SpriteAnimation, { clip: "hero/run" });
  const eye = ctx.spawn();
  ctx.setTransform(eye, { position: [0, 0, 10] });
  ctx.add(eye, Lens, { orthographic: true, height: 12 });
  ctx.add(eye, Camera2D, { zoom: 4 });
} });
```

| `Sprite` | |
| --- | --- |
| `image` | The name of a picture. A `SpriteAnimation` goes before it. |
| `flipX`, `flipY`, `color` | Mirrored; multiplied, with transparency in the last number. |
| `size`, `fill` | Width and height in the world. With a `border` that keeps its size, and `fill: "tile"` repeats the middle. |
| `look` | The name of a `sprites.look`. |
| `glow` | How bright it is without a lamp, where there is light: 1 for signs and panels, more for fire. |

- `sprites.play(ctx, e, "hero/jump", { then: "hero/run" })` starts a clip unless it plays already. `SpriteAnimation` has `time`, `speed` (below 0 backwards) and `playing`, to be set like any component.
- `ctx.events(Cue)` tells `{ entity, clip, cue }` when a picture with a cue begins, `ctx.events(Ended)` when a clip that does not loop is over. The system names them in `reads`.
- `sprites.now(e)` says what is seen, `sprites.picture(name)` how large it is, `sprites.clip(name, …)` makes a clip while the game runs.
- `filter: "smooth"` is for painted art. Pixel art, the default, stays sharp at any size without flickering: edges between two pixels are as smooth as the screen allows, everything else is untouched.
- `alpha: "mask"` is quicker for thousands of sprites that have no half transparent pixels.
- `normals` gives a picture relief under `Light2D`.
- `Ordered { foot }` puts what stands lower in front, for games seen from above.

### Looks

```ts
sprites.look("outline", {
  uniforms: { ink: "vec4" }, values: { ink: [1, 1, 0, 1] },
  code: `void look(inout Surface s, SpriteInfo i, SurfaceContext ctx) {
    float beside = max(max(spriteAt(i, float2(1, 0)).a, spriteAt(i, float2(-1, 0)).a), max(spriteAt(i, float2(0, 1)).a, spriteAt(i, float2(0, -1)).a));
    s.albedo = lerp(s.albedo, u.ink, saturate(beside - s.albedo.a));
  }`,
});
```

`s.albedo` is the picture times `color`; light comes after it. `SpriteInfo` has `texel` (the place in the page), `cover` (texels in a pixel of the screen), `local` (0 to 1 over the picture, from the upper left corner) and `glow`; `spriteAt(i, away)` is the picture some texels beside this one. `blend: "additive"`, `depthWrite`, `stencil` and `textures` are those of materials. `lighting: "scene"` lights sprites by the lamps of a 3D scene, `"none"` never. `sprites.setLook(ctx, "outline", { ink })` changes values for all at once; for one alone use `Sprite.color`.

## Tiles

```ts
import { TileMap, tiles } from "@haniya/2d-kit";

tiles.set("ground", {
  picture: asset.texture("Art/ground.png"), grid: [16, 16],
  tiles: {
    "0-46": { solid: true, kind: "wall" },
    50: { kind: "water", animation: [{ tile: 50, seconds: 0.2 }, { tile: 51, seconds: 0.2 }] },
    52: { solid: true, shape: [[0, 0], [1, 0], [1, 1]] },          // A slope.
    53: { kind: "chest", data: { gold: 10 } },
  },
  terrains: { wall: { layout: "blob47" } },
});
tiles.map("level1", {
  legend: { "#": { terrain: "wall" }, ".": 60, "~": 50, "c": 53 },
  layers: [{ name: "ground", rows: ["#####", "#.~.#", "#..c#", "#####"] }],
  objects: [{ name: "start", kind: "spawn", at: [1.5, 1.5] }],
});
```

`ctx.add(e, TileMap, { map: "level1" })` shows it. The first row is the uppermost; cell 0, 0 is the lower left one and begins at the entity. A map is there from the step after it was added (`tiles.ready`). `tiles.map(key, (g) => ({ … }))` makes one up when the game is built, with `{ lifetime: "load" }` whenever it starts. Maps have no size that they must stay in: put a tile anywhere.

| | |
| --- | --- |
| `tiles.get(map, layer, x, y)` | Tile, `kind`, `solid`, `data` and how it is turned; `null` when empty. `tiles.read` gives the numbers of an area. |
| `tiles.put`, `tiles.fill` | Change cells; `null` takes the tile away. Seen in the same step. |
| `tiles.paint(map, layer, cells, "wall")` | Makes cells part of a terrain; the edges around them follow. |
| `tiles.cellAt(ctx, map, x, y)`, `tiles.middle` | From a place in the world to a cell, and back. |
| `tiles.way(map, from, to, { costs: { water: 5 } })` | The cheapest way; around what is solid and not across its corners. `closed` are cells where others stand, `near: true` goes as close as one can. |
| `tiles.outlines(map, { layers, box })` | Lines around what is solid, without the seams between tiles. |
| `tiles.about(map)` | Layers, bounds and the objects on it. |
| `tiles.setLayer(map, layer, { visible, alpha, z })` | |

Ground for `physics-box2d`, and again whenever solid tiles changed:

```ts
physics.configure({ unitsPerMetre: 1 });       // At the top level: how many units of the world a metre is.

if (map !== null && tiles.ready(map) && ground.length === 0)
  for (const [i, { points, closed }] of tiles.outlines(map).entries()) {
    physics.putLine(`ground${i}`, points, closed);
    const piece = ctx.spawn();                  // Where the map is.
    ctx.setTransform(piece, { position: [0, 0, 0] });
    ctx.add(piece, Collider, { baked: `ground${i}` });
    ground.push(piece);
  }
```

`shape: "isometric"` and `"hexagonal"` (with `side` and `stagger`) change where cells are; all functions work the same. Terrains are for square and isometric maps.

**Terrains** choose a tile by its neighbours. `blob47` and `edges16` name common orders of tiles, `box` three rows of three; `tiles: { 255: [7, 8, 9], … }` names each case: the sum of the neighbours that belong to it, N 1, NE 2, E 4, SE 8, S 16, SW 32, W 64, NW 128. Of several tiles one is chosen by its place, and where none fits, the nearest.

**Tiled**: `tiles.set("ground", { tiled: "Maps/ground.tsx" })` and `tiles.map("level1", { tiled: "Maps/level1.tmx" })`, or the same as `.tsj` and `.tmj`. Say the sets first; a set inside of a map is `{ tiled: "Maps/level1.tmx", name: "ground" }`. The properties `solid` and `opaque`, collision shapes, classes, animations, terrains with edges, groups, opacity, infinite maps, flipped tiles, objects and their properties come along. Other properties are in `data`. A layer that is one picture comes as an object of the kind `image` with its place and the name of the file. Columns that are staggered and layers packed with Zstandard are refused; the message says what to choose in Tiled.

## Light

With a `Light2D`, or after `lights.ambient([0.1, 0.1, 0.25])`, sprites and maps are as bright as the light that falls on them. What is solid ends it, unless a tile says `opaque: false`; other things do with an `Occluder2D`.

```ts
ctx.add(torch, Light2D, { color: [1, 0.7, 0.4], radius: 6, intensity: 1.5 });
ctx.add(lamp, Light2D, { angle: 0.8, radius: 12 });              // A cone along its x.
ctx.add(crate, Occluder2D, { size: [1, 1] });                  // Or shape: "circle", or a name given to lights.shape.
lights.ambient([0.4, 0.4, 0.6]);                                // Any time, such as every step of a dusk.
```

Lamps light what is on layer 1, or on `lights.configure({ layers })`. Put the interface on another layer, seen by a second camera, and it stays as bright as it was drawn:

```ts
ctx.add(face, Lens, { orthographic: true, height: 720, layers: 2, order: 1 });   // At z = 10; the world has layers: 1.
ctx.add(panel, Canvas, { layer: 1 });          // From the engine: over the picture of the world. Without it the second camera wipes that first.
ctx.add(panel, Sprite, { image: "panel", size: [400, 120], layers: 2 });          // Give its atlas `pixels: 1 / 3` for three units to a pixel.
```

`size` makes shadows softer, `into` is how far walls are lit on their side, `height` is for pictures with normals. `lights.configure({ scale: 1, directions: 4096 })` is finer and takes longer. Text and other meshes are not lit by them. `lights.picture(ctx)` is the light itself, for shaders of your own.

## Camera

`Camera2D` on an entity with a `Lens`: `follow`, `offset`, `smooth`, a `dead` zone, `limits` (left, bottom, right, top) and `shake`. `zoom` is how many pixels of the screen one pixel of the art takes; the height of the lens follows from the window.

## For the one who develops

`{ op: "package", name: "@haniya/2d-kit", question: { entity } }` of `haniya v2` says what a sprite shows or what a map is like, `{ tile: { entity, x, y } }` the tile of every layer there, `{ names: true }` all pictures and clips. `ctx.capture(…, { packages: true })` keeps the tiles that were changed.
