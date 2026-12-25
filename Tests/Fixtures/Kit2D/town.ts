// What Tests/V2Kit2D.py looks at. One pixel of the art is one of the picture, and a cell is 16 of them.
import { Canvas, defineAsset, defineScene, defineSystem, gen, Lens, MeshInstance, Transform, type EntityId, type StepContext, type WorldState } from "@haniya/engine";
import { Camera2D, Cue, Ended, Light2D, Occluder2D, Ordered, Sprite, SpriteAnimation, TileMap, lights, sprites, tiles } from "@haniya/2d-kit";

type Color = readonly number[];
const none = [0, 0, 0, 0], red = [255, 0, 0, 255], green = [0, 255, 0, 255], blue = [0, 0, 255, 255], white = [255, 255, 255, 255], gray = [128, 128, 128, 255], yellow = [255, 255, 0, 255];
const paint = (key: string, width: number, height: number, at: (x: number, y: number) => Color) => defineAsset(key, () => gen.image({ width, height, pixels: new Uint8Array(width * height * 4).map((_, i) => at((i >> 2) % width, Math.floor((i >> 2) / width))[i & 3]!) }));

// Four frames of 8 x 8: a square of 4 x 4 in the upper left corner, each of another colour, and nothing around it.
const frames = paint("frames", 32, 8, (x, y) => ((x & 7) < 4 && y < 4 ? [red, green, blue, white][x >> 3]! : none));
const panel = paint("panel", 6, 6, (x, y) => (x < 2 || y < 2 || x > 3 || y > 3 ? red : (x + y) & 1 ? green : blue));
const bumpy = paint("bumpy", 8, 8, () => gray), bumps = paint("bumps", 8, 8, (x) => (x < 4 ? [38, 128, 218, 255] : [218, 128, 218, 255]));
sprites.atlas("art", {
  pictures: { guy: { picture: frames, grid: [8, 8], pivot: [0, 1] }, panel: { picture: panel, border: 2, pivot: [0, 0] }, bumpy: { picture: bumpy, normals: bumps }, dog: { aseprite: "Art/dog.json" } },
  clips: { walk: { images: "guy", cells: "0-3", seconds: [0.05, 0.05, 0.1, 0.1], cues: { 1: "left", 3: "right" } }, fall: { images: "guy", cells: [2, 3], fps: 30, loop: false }, sway: { images: "guy", cells: "0-2", loop: "pingpong" } },
});
sprites.look("flash", { uniforms: { much: "float" }, values: { much: 0 }, code: "void look(inout Surface s, SpriteInfo i, SurfaceContext ctx) { s.albedo.rgb = lerp(s.albedo.rgb, float3(1, 1, 1), u.much); }" });

// 0 grass, 1 a tile with a frame around it, 2 and 3 water that moves, 4 a slope, 5 a wall; from 8 on a terrain of 16.
const sheet = paint("sheet", 128, 48, (px, py) => {
  const t = (py >> 4) * 8 + (px >> 4), x = px & 15, y = py & 15;
  if (t === 1) return x === 0 || y === 0 || x === 15 || y === 15 ? white : blue;
  if (t === 2 || t === 3) return t === 2 ? blue : [0, 255, 255, 255];
  if (t === 4) return y >= 15 - x ? gray : none;
  const sides = t - 8;
  if (t >= 8) return (y < 2 && !(sides & 1)) || (x > 13 && !(sides & 2)) || (y > 13 && !(sides & 4)) || (x < 2 && !(sides & 8)) ? red : yellow;
  return t === 5 ? gray : green;
});
tiles.set("yard", { picture: sheet, grid: [16, 16], tiles: {
  "2-3": { kind: "water" }, 2: { animation: [{ tile: 2, seconds: 0.1 }, { tile: 3, seconds: 0.1 }] }, 4: { solid: true, shape: [[0, 0], [1, 0], [1, 1]] }, 5: { solid: true, data: { hard: 3 } }, "8-23": { solid: true, opaque: false } },
  terrains: { hedge: { layout: "edges16", first: 8 } } });
tiles.map("yard1", { legend: { "#": 5, "~": 2, "/": 4, h: { terrain: "hedge" }, o: 1 }, layers: [
  { name: "ground", rows: Array.from({ length: 11 }, (_, y) => Array.from({ length: 20 }, (_, x) => (x > 12 && x < 16 && y > 2 ? 2 : 0))) },
  { name: "things", rows: ["....................", "..o.................", "....................", "....................", ".......#............", ".......#............", ".......#............", "..hhh..#/...........", "..h.................", "....................", "...................."] },
], objects: [{ name: "start", kind: "spawn", at: [2.5, 3.5], data: { gold: 5 } }] });
tiles.map("hive", { sets: ["yard"], shape: "hexagonal", cell: [1, 1], side: 0.5, layers: [{ name: "cells", rows: Array.from({ length: 8 }, () => [0, 0, 0, 0, 5, 0, 0, 0]).with(0, [0, 0, 0, 0, 0, 0, 0, 0]) }] });
tiles.map("hill", { sets: ["yard"], shape: "isometric", cell: [2, 1], layers: [{ name: "cells", rows: Array.from({ length: 8 }, () => [0, 0, 0, 5, 0, 0, 0, 0]).with(0, [0, 0, 0, 0, 0, 0, 0, 0]) }] });
tiles.set("rocks", { tiled: "Maps/rocks.tsx" });
tiles.set("inner", { tiled: "Maps/cave.tmj", name: "inner" });
tiles.map("cave", { tiled: "Maps/cave.tmj" });
tiles.map("cavern", { tiled: "Maps/cavern.tmx" });

defineScene("main", (s) => {
  s.add("eye", { lens: { orthographic: true, height: 10 }, position: [10, 5.625, 10] }).with(Camera2D, { zoom: 1 });
  s.add("yard", {}).with(TileMap, { map: "yard1" });
  for (const [i, name] of ["guy/0", "guy/1"].entries()) s.add(`guy${i}`, { position: [1 + i, 2, 0.5] }).with(Sprite, { image: name, flipX: i === 1 });
  s.add("panel", { position: [4, 1, 0.5] }).with(Sprite, { image: "panel", size: [2, 1] });
  s.add("tiled", { position: [4, 2.5, 0.5] }).with(Sprite, { image: "panel", size: [1, 0.75], fill: "tile" });
  s.add("dog", { position: [6.5, 1, 0.5] }).with(Sprite, { image: "dog/0" });
  s.add("walker", { position: [1, 9.5, 0.5] }).with(Sprite, {}).with(SpriteAnimation, { clip: "walk" });
  s.add("faller", { position: [2, 9.5, 0.5] }).with(Sprite, {}).with(SpriteAnimation, { clip: "fall", then: "sway" });
  s.add("lit", { position: [8.5, 10.4, 0.5] }).with(Sprite, { image: "bumpy" });
  s.add("front", { position: [17.5, 9, 0] }).with(Sprite, { image: "guy/2" }).with(Ordered, { z: 0.5, scale: 0.01 });
  s.add("behind", { position: [17.5, 9.0625, 0] }).with(Sprite, { image: "guy/3" }).with(Ordered, { z: 0.5, scale: 0.01 });
});

const tell = (value: unknown) => console.log("told " + JSON.stringify(value));
const of = (ctx: StepContext, name: string): EntityId => ctx.sceneObject("main", name)!;
let kept: WorldState | undefined, lamp: EntityId | undefined, other: EntityId | undefined;
const round = (map: EntityId, ctx: StepContext) => { let wrong = 0; for (let y = -9; y < 9; ++y) for (let x = -9; x < 9; ++x) { const [a, b] = tiles.middle(ctx, map, x, y), c = tiles.cellAt(ctx, map, a + 0.2, b - 0.15); if (c[0] !== x || c[1] !== y) ++wrong; } return wrong; };

defineSystem({ name: "game", reads: [Cue, Ended, Sprite], writes: [Sprite, SpriteAnimation, TileMap, Transform, MeshInstance, Camera2D, Light2D, Occluder2D], run(ctx) {
  const now = Number(ctx.tick), key = (k: string) => ctx.input.keyPressed(`Key${k}` as never);
  for (const e of ctx.events(Cue)) if (now < 60) tell({ cue: [now, e.clip, e.cue] });
  for (const e of ctx.events(Ended)) tell({ ended: [now, e.clip] });
  const yard = of(ctx, "yard");
  if (key("Q")) {
    const box = tiles.outlines(yard, { layers: ["things"] });
    tell({ at: tiles.get(yard, "things", 7, 4), empty: tiles.get(yard, "things", 0, 0), cell: tiles.cellAt(ctx, yard, 7.9, 4.1), middle: tiles.middle(ctx, yard, 7, 4), row: [...tiles.read(yard, "things", 1, 2, 6, 2)], solid: [tiles.solid(yard, 7, 4), tiles.solid(yard, 9, 4)] });
    tell({ outlines: box, box: tiles.outlines(yard, { box: [7, 5, 1, 2] }) });
    const straight = tiles.way(yard, [5, 5], [9, 5]), dry = tiles.way(yard, [11, 1], [17, 1], { costs: { water: 9 } }), never = tiles.way(yard, [11, 1], [17, 1], { costs: { water: Infinity } });
    tell({ way: straight, dry: dry!.cells.map(([, y]) => y), never: never && never.cells.map(([, y]) => y), wall: tiles.way(yard, [5, 5], [7, 5]), near: tiles.way(yard, [5, 5], [7, 5], { near: true }), square: tiles.way(yard, [5, 5], [9, 5], { diagonal: false })!.cost });
    tell({ about: tiles.about(yard), picture: sprites.picture("panel"), dog: [sprites.picture("dog/0"), sprites.clips()["dog/run"]] });
  }
  if (key("E")) { tiles.put(yard, "things", 9, 9, { tile: 4, flipX: true }); tiles.put(yard, "things", 10, 9, { tile: 4, flipY: true }); tiles.put(yard, "things", 11, 9, { tile: 4, swap: true }); tiles.fill(yard, "things", 0, 0, 2, 1, 1); tiles.paint(yard, "things", [[5, 3], [3, 2]], "hedge"); tiles.put(yard, "things", 7, 6, null); }
  if (key("G")) tell({ changed: [tiles.get(yard, "things", 7, 6), tiles.get(yard, "things", 0, 0)?.tile, tiles.get(yard, "things", 4, 3)?.tile], state: sprites.now(of(ctx, "walker")) });
  if (key("K")) kept = JSON.parse(JSON.stringify(ctx.capture([TileMap], [TileMap, Transform], { packages: true })));
  if (key("R")) ctx.restore(kept!, { replace: [TileMap] });
  if (key("L")) {
    lights.ambient([0.1, 0.1, 0.1]);
    lamp = ctx.spawn(), ctx.setTransform(lamp, { position: [5.5, 5.5, 0] }), ctx.add(lamp, Light2D, { radius: 9, intensity: 2, falloff: 1, into: 0.5, height: 0.5 });
    other = ctx.spawn(), ctx.setTransform(other, { position: [4, 8, 0] }), ctx.add(other, Occluder2D, { shape: "circle" });
    ctx.set(of(ctx, "panel"), Sprite, { glow: 1 });
    // An interface as most games have it: 720 units high, for a camera of its own, and no lamp shines on it.
    const face = ctx.spawn(), sign = ctx.spawn();
    ctx.setTransform(face, { position: [0, 0, 10] }), ctx.add(face, Lens, { orthographic: true, height: 720, layers: 2, order: 1 });
    ctx.setTransform(sign, { position: [-600, -340, 0] }), ctx.add(sign, Canvas, {}), ctx.add(sign, Sprite, { image: "panel", size: [160, 160], layers: 2 });
  }
  if (key("O")) ctx.destroy(lamp!), ctx.destroy(other!), lights.ambient(null);
  if (key("N")) { sprites.setLook(ctx, "flash", { much: 1 }); ctx.set(of(ctx, "guy0"), Sprite, { look: "flash" }); }
  if (key("M")) for (const [map, x] of [["hive", 0], ["hill", 0]] as const) { const e = ctx.spawn(); ctx.setTransform(e, { position: [x, 100, 0] }); ctx.add(e, TileMap, { map }); }
  if (key("T")) for (const map of ["cave", "cavern"]) { const e = ctx.spawn(); ctx.setTransform(e, { position: [0, 200, 0] }); ctx.add(e, TileMap, { map }); }
  if (key("Y")) ctx.query([TileMap], (q) => { for (const [i, map] of q.TileMap.map.entries()) {
    const e = q.entities[i] as EntityId;
    if (map === "hive" || map === "hill") tell({ [map]: { lost: round(e, ctx), way: tiles.way(e, [2, 2], [6, 2]), lines: tiles.outlines(e).map((l) => [l.closed, l.points.length]) } });
    if (map.startsWith("cave")) tell({ [map]: { about: tiles.about(e), cells: [...tiles.read(e, "floor", 0, 0, 4, 3)], corner: tiles.get(e, "floor", 3, 2), rock: tiles.get(e, "over/rocks", 1, 1), lines: tiles.outlines(e, { layers: ["over/rocks"] }) } });
  } });
  if (key("Z")) ctx.set(of(ctx, "eye"), Camera2D, { zoom: 3 });
  if (key("X")) tiles.setLayer(yard, "things", { visible: false });
  if (key("F")) ctx.set(of(ctx, "eye"), Camera2D, { follow: of(ctx, "walker"), smooth: 0, limits: [0, 0, 20, 11.25] });
  if (key("B")) try { ctx.set(of(ctx, "guy1"), Sprite, { image: "guy/9" }); } catch (e) { tell(String(e)); }
} });
