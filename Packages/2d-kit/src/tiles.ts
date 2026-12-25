/** Sets of tiles and maps of them: what they are when the game is built, and how they are asked and changed while it runs. */
import { defineAsset, ext, gen, type AssetOptions, type ContentNode, type EntityId, type GeneratorContext, type JsonValue, type StepContext } from "@haniya/engine";
import type { AtlasOptions, Pair } from "./data";
import { addAtlas } from "./sprites";
import { tiledMap, tiledSet } from "./tiled";

export interface TileInfo {
  /** Nobody walks there, and light ends there. */ solid?: boolean;
  /** Light ends there, or, with false, goes on although it is solid. */ opaque?: boolean;
  /** Only this part of it is, as corners from 0, 0 for its lower left corner to 1, 1: slopes and half tiles. */ shape?: readonly Pair[];
  /** What it is, such as "water": tiles.way and the game ask for it. */ kind?: string;
  /** Anything else the game wants to know of it. */ data?: JsonValue;
  /** Shows other tiles in turn. */ animation?: readonly { tile: number; seconds: number }[];
}
/** Tiles that choose themselves by their neighbours. A tile is right where the neighbours that belong to the same terrain are: the sum of N 1, NE 2, E 4, SE 8, S 16, SW 32, W 64 and NW 128,
    where corners count only between two sides that belong to it. Where none fits, the nearest is taken. */
export type Terrain = { joins?: readonly string[] } & (
  | { /** By that sum; of several tiles one is chosen by the place. */ tiles: Readonly<Record<number, number | readonly number[]>> }
  | { /** "blob47": the 47 sums there are, in ascending order. "edges16": N 1, E 2, S 4 and W 8, without corners. "box": three rows of three, with the corners outside and the middle in the middle. */
      layout: "blob47" | "edges16" | "box"; /** The first tile. */ first?: number; /** Tiles in a row of the picture, for "box". */ columns?: number });
export interface SetOptions extends Pick<AtlasOptions, "pixels" | "filter" | "around" | "largest" | "alpha"> {
  picture?: ContentNode;
  normals?: ContentNode;
  /** The size of a tile in pixels. */
  grid?: Pair;
  margin?: number;
  spacing?: number;
  count?: number;
  /** Instead of all this: a tile set of Tiled, .tsj or .tsx, or a map that has one inside. Properties "solid" and "opaque", collision shapes, classes, animations and terrains come with it. */
  tiled?: string;
  /** Which one of a map with several. */
  name?: string;
  /** By number, or several at once: "0-7,12". */
  tiles?: Readonly<Record<string | number, TileInfo>>;
  terrains?: Readonly<Record<string, Terrain>>;
}
export interface Cell { set?: string; tile: number; flipX?: boolean; flipY?: boolean; /** Across the diagonal from upper left to lower right, before the others. */ swap?: boolean }
/** Of a map that is written down: a tile, or a terrain. */
export type Sign = number | Cell | { terrain: string; set?: string } | null;
export interface MapLayer {
  name: string;
  /** Text, the top row first, with what each letter means in `legend`; or tiles by number, -1 for none; */
  rows?: readonly (string | readonly number[])[];
  /** or single cells, with y up. */
  cells?: (readonly [x: number, y: number, sign: Sign])[];
  /** The cell of its lower left corner. */ x?: number; y?: number;
  /** In front of or behind the entity; each layer is 0.01 before the last one by default. */ z?: number;
  alpha?: number;
  visible?: boolean;
}
/** Something that lies on a map and is no tile: where the player starts, a door, an area. */
export interface MapObject {
  name: string; kind: string; layer?: string; id?: number;
  /** Its middle, in units from the entity of the map. */ at: Pair;
  size?: Pair; angle?: number; points?: Pair[]; closed?: boolean; ellipse?: boolean; tile?: Cell; text?: string;
  data?: Readonly<Record<string, JsonValue>>;
}
export interface MapOptions {
  /** The names of tiles.set; the first is meant where none is named. */ sets?: readonly string[];
  /** The size of a cell in units; that of a tile of the first set by default. */ cell?: Pair;
  shape?: "square" | "isometric" | "hexagonal";
  /** Of hexagons: how long their upright sides are; */ side?: number;
  /** and which rows are shifted to the right: 1 for the odd ones. */ stagger?: 0 | 1;
  legend?: Readonly<Record<string, Sign>>;
  layers: readonly MapLayer[];
  objects?: readonly MapObject[];
}
export interface MapInfo {
  map: string; shape: string; cell: [number, number]; sets: string[];
  layers: { name: string; z: number; alpha: number; visible: boolean; tiles: number }[];
  /** The cells that are not empty. */ bounds: { x: number; y: number; width: number; height: number } | null;
  objects: MapObject[];
}
export interface TileAt { set: string; tile: number; solid: boolean; opaque: boolean; kind: string; terrain?: string; data?: any; flipX: boolean; flipY: boolean; swap: boolean }
export interface WayOptions {
  /** Which layers count; all by default. */ layers?: readonly string[];
  /** Also across corners, true by default. */ diagonal?: boolean;
  /** Cells without any tile can be walked on, true by default. */ empty?: boolean;
  /** What a cell of a kind costs, 1 by default; Infinity is never. */ costs?: Readonly<Record<string, number>>;
  /** Cells that somebody stands on. */ closed?: readonly Pair[];
  /** When there is no way, one to the nearest cell that can be reached. */ near?: boolean;
}

interface Set { key: string; o: SetOptions; pixels: number; files: string[] }  // Nothing else, so that the build knows when it is the same.
const sets = new Map<string, Set>();
const kBlob = Array.from({ length: 256 }, (_, m) => m).filter((m) => [1, 3, 5, 7].every((b) => !((m >> b) & 1) || ((m >> (b - 1)) & 1 && (m >> ((b + 1) % 8)) & 1)));
const setOf = (key: string): Set => {
  const s = sets.get(key);
  if (!s) throw new RangeError(`there is no tile set "${key}"; tiles.set made ${[...sets.keys()].join(", ") || "none"}`);
  return s;
};
type Read = SetOptions & { images?: Map<number, { picture: ContentNode; x: number; y: number; width: number; height: number }> };
function read(g: GeneratorContext, o: SetOptions): Read {
  if (!o.tiled) return o;
  const { image, options } = tiledSet(g.readText(o.tiled), o.tiled, o.name);
  return { ...options, ...(image && { picture: image }), ...o, tiles: { ...options.tiles, ...o.tiles }, terrains: { ...options.terrains, ...o.terrains } };
}
const listOf = (what: string, where: string): number[] => what.split(",").flatMap((part) => {
  const m = /^\s*(\d+)\s*(?:-\s*(\d+))?\s*$/.exec(part);
  if (!m) throw new RangeError(`${where}: "${what}" is no list of tiles such as "0-7,12"`);
  return Array.from({ length: Number(m[2] ?? m[1]) - Number(m[1]) + 1 }, (_, i) => Number(m[1]) + i);
});
function terrainOf(name: string, t: Terrain, where: string): Record<number, number[]> {
  if ("tiles" in t) return Object.fromEntries(Object.entries(t.tiles).map(([m, v]) => [m, typeof v === "number" ? [v] : [...v]]));
  const first = t.first ?? 0;
  if (t.layout === "blob47") return Object.fromEntries(kBlob.map((m, i) => [m, [first + i]]));
  if (t.layout === "edges16") return Object.fromEntries(Array.from({ length: 16 }, (_, i) => [(i & 1) | ((i & 2) << 1) | ((i & 4) << 2) | ((i & 8) << 3), [first + i]]));
  if (!t.columns) throw new RangeError(`${where}: terrain "${name}" is a "box", and needs "columns": how many tiles are in a row of the picture`);
  const [n, e, s, w] = [1, 4, 16, 64], sides = [e + s, e + s + w, s + w, n + e + s, n + e + s + w, n + s + w, n + e, n + e + w, n + w];
  const corners = (m: number) => [[2, n + e], [8, e + s], [32, s + w], [128, n + w]].reduce((a, [bit, both]) => ((m & both!) === both ? a | bit! : a), m);
  return Object.fromEntries(sides.map((m, i) => [corners(m), [first + Math.floor(i / 3) * t.columns! + (i % 3)]]));
}
const rulesOf = (key: string, o: SetOptions) => {
  const all: Record<string, Record<string, unknown>> = {};
  for (const [which, info] of Object.entries(o.tiles ?? {}))
    for (const n of listOf(which, `tile set "${key}"`))
      all[n] = { ...all[n], ...info, ...(info.shape && { shape: info.shape.map(([x, y]) => [x - 0.5, y - 0.5]) }), ...(info.animation && { animation: info.animation.map((f) => [f.tile, f.seconds]) }) };
  return { tiles: all, terrains: Object.entries(o.terrains ?? {}).map(([name, t]) => ({ name, joins: t.joins ?? [], tiles: terrainOf(name, t, `tile set "${key}"`) })) };
};
const bytes = (text: string): Uint8Array => Uint8Array.from(text.replace(/[^\0-\x7f]/g, (c) => `\\u${c.charCodeAt(0).toString(16).padStart(4, "0")}`), (c) => c.charCodeAt(0));

const kEmpty = -1, kFlipX = 1 << 28, kFlipY = 1 << 29, kSwap = 1 << 30;
const number = (c: number | Cell | null, names: readonly string[], where: string): number => {
  if (c === null || c === -1) return kEmpty;
  const cell = typeof c === "number" ? { tile: c } : c, set = cell.set === undefined ? 0 : names.indexOf(cell.set);
  if (set < 0) throw new RangeError(`${where} has no tile set "${cell.set}"; it has ${names.join(", ")}`);
  if (!(Number.isInteger(cell.tile) && cell.tile >= 0 && cell.tile < 1 << 20)) throw new RangeError(`${where}: ${cell.tile} is no number of a tile`);
  return cell.tile | (set << 20) | (cell.flipX ? kFlipX : 0) | (cell.flipY ? kFlipY : 0) | (cell.swap ? kSwap : 0);
};

function encode(key: string, o: MapOptions, g: GeneratorContext): Uint8Array {
  const names = o.sets ?? [...sets.keys()].slice(0, 1), where = `map "${key}"`;
  if (!names.length) throw new RangeError(`${where} needs a tile set; tiles.set makes them`);
  const given = names.map((n) => read(g, setOf(n).o)), first = setOf(names[0]!), grid = given[0]!.grid;
  const cell = o.cell ?? (grid ? [grid[0] / first.pixels, grid[1] / first.pixels] : [1, 1]);
  if (!(cell[0]! > 0 && cell[1]! > 0)) throw new RangeError(`${where}: a cell is larger than 0`);
  const sign = (s: Sign): number => {
    if (s === null || typeof s !== "object" || !("terrain" in s)) return number(s, names, where);
    for (const [i, n] of names.entries()) {
      const at = s.set === undefined || s.set === n ? Object.keys(given[i]!.terrains ?? {}).indexOf(s.terrain) : -1;
      if (at >= 0) return -2 - ((i << 20) | at);
    }
    throw new RangeError(`${where}: no tile set of it has a terrain "${s.terrain}"`);
  };
  const legend = new Map(Object.entries(o.legend ?? {}).map(([k, v]) => [k, sign(v)]));
  const blocks: Int32Array[] = [];
  const layers = o.layers.map((l, i) => {
    let x = l.x ?? 0, y = l.y ?? 0, width = 0, height = 0, cells: Int32Array;
    if (l.rows) {
      height = l.rows.length, width = Math.max(0, ...l.rows.map((r) => (typeof r === "string" ? [...r].length : r.length))), cells = new Int32Array(width * height).fill(kEmpty);
      for (const [r, row] of l.rows.entries()) for (const [c, v] of (typeof row === "string" ? [...row] : row).entries()) {
        let n = kEmpty;
        if (typeof v === "number") n = number(v, names, where);
        else if (legend.has(v)) n = legend.get(v)!;
        else if (v !== " " && v !== ".") throw new RangeError(`${where}, layer "${l.name}", row ${r + 1}: "${v}" is not in the legend`);
        cells[(height - 1 - r) * width + c] = n;
      }
    } else {
      let x1 = -Infinity, y1 = -Infinity;
      x = Infinity, y = Infinity;
      for (const [a, b] of l.cells ?? []) x = Math.min(x, a), y = Math.min(y, b), x1 = Math.max(x1, a), y1 = Math.max(y1, b);
      if (x > x1) x = y = 0; else width = x1 - x + 1, height = y1 - y + 1;
      cells = new Int32Array(width * height).fill(kEmpty);
      for (const [a, b, s] of l.cells ?? []) cells[(b - y) * width + a - x] = sign(s);
      x += l.x ?? 0, y += l.y ?? 0;
    }
    blocks.push(cells);
    return { name: l.name, x, y, width, height, z: l.z ?? i * 0.01, alpha: l.alpha ?? 1, visible: l.visible ?? true };
  });
  if (new Set(layers.map((l) => l.name)).size < layers.length) throw new RangeError(`${where}: two layers have the same name`);
  const head = bytes(JSON.stringify({ shape: o.shape ?? "square", cell, side: o.side ?? 0, stagger: o.stagger ?? 1, sets: names, layers, objects: o.objects ?? [] }));
  let at = (head.length + 4) & ~3;
  const out = new Uint8Array(at + blocks.reduce((n, b) => n + b.byteLength, 0));
  out.set(head);
  for (const b of blocks) out.set(new Uint8Array(b.buffer, b.byteOffset, b.byteLength), at), at += b.byteLength;
  return out;
}

const cells = (list: readonly Pair[]): Int32Array => Int32Array.from(list.flatMap(([x, y]) => [x, y]));
const namesOf = (map: EntityId): string[] => ext.kit2d_setsOf(map).split("\n").slice(0, -1);
const cellFrom = (n: number, names: readonly string[]): Required<Cell> | null => (n < 0 ? null : { set: names[(n >> 20) & 255]!, tile: n & 0xfffff, flipX: (n & kFlipX) !== 0, flipY: (n & kFlipY) !== 0, swap: (n & kSwap) !== 0 });

export const tiles = {
  /** Tiles from one picture. Its key is also that of an atlas: Sprites show key/0, key/1 ... At the top level of a file. */
  set(key: string, o: SetOptions): void {
    if (!o.tiled && (!o.picture || !o.grid)) throw new RangeError(`tile set "${key}" needs a picture and a grid, or a file of Tiled`);
    const files = o.tiled ? [o.tiled] : [], pixels = o.pixels ?? 16;
    const pictures = (g: GeneratorContext): AtlasOptions["pictures"] => {
      const s = read(g, o);
      if (s.images) {
        // One picture for each tile. Numbers that are left out show the first.
        const most = Math.max(...s.images.keys()), any = s.images.values().next().value!;
        return Object.fromEntries(Array.from({ length: most + 1 }, (_, i) => { const p = s.images!.get(i) ?? any; return [`${key}/${i}`, { picture: p.picture, parts: { "": { x: p.x, y: p.y, width: p.width, height: p.height } } }]; }));
      }
      return { [key]: { picture: s.picture!, grid: s.grid!, margin: s.margin ?? 0, spacing: s.spacing ?? 0, count: s.count ?? 0, ...(s.normals && { normals: s.normals }) } };
    };
    addAtlas(key, { ...o, pixels, trim: false }, pictures, files, o.normals !== undefined, true);
    defineAsset(`${key}.rules`, (g) => gen.data({ bytes: bytes(JSON.stringify(rulesOf(key, read(g, o)))) }), { files });
    sets.set(key, { key, o, pixels, files });
    ext.kit2d_set(key);
  },
  /** A map for TileMap.map, made when the game is built. A function makes it up: caves, mazes, or from a file of your own. { tiled } reads a map of Tiled, .tmj or .tmx, whose
      tile sets are those that tiles.set reads from the same files. */
  map(key: string, o: MapOptions | { tiled: string } | ((g: GeneratorContext) => MapOptions), opts: AssetOptions = {}): void {
    const all = [...sets.values()], tiled = typeof o === "object" && "tiled" in o ? o.tiled : undefined;
    defineAsset(key, (g) => gen.data({
      bytes: encode(key, tiled === undefined ? (typeof o === "function" ? o(g) : (o as MapOptions)) : tiledMap(g.readText(tiled), tiled, all.find((s) => s.o.tiled)?.pixels ?? 16, (source, name) => {
        const s = all.find((one) => (source !== undefined ? one.o.tiled === source : one.o.tiled === tiled && (one.o.name ?? name) === name)) ?? all.find((one) => one.key === name);
        if (!s) throw new RangeError(`${tiled} uses the tile set ${source ?? `"${name}" inside of it`}; say so before: tiles.set("${name || "ground"}", { tiled: "${source ?? tiled}"${source ? "" : `, name: "${name}"`} })`);
        return s.key;
      }), g),
    }), { ...opts, files: [...(opts.files ?? []), ...(tiled ? [tiled] : []), ...all.flatMap((s) => s.files)] });
  },

  /** What a map is like, and the objects on it. A TileMap is there from the step after it was added; ready says so. */
  about: (map: EntityId): MapInfo => JSON.parse(ext.kit2d_about(map)) as MapInfo,
  ready: (map: EntityId): boolean => ext.kit2d_maps().includes(map),
  /** The tile of a cell with all that its set says of it; null when it is empty. */
  get(map: EntityId, layer: string, x: number, y: number): TileAt | null {
    const n = ext.kit2d_get(map, layer, x, y, 1, 1)[0]!, c = cellFrom(n, namesOf(map));
    return c && { ...(JSON.parse(ext.kit2d_tile(map, n)) as TileAt), ...c };
  },
  /** The numbers of the tiles of an area, row by row from the bottom, -1 where there is none. */
  read: (map: EntityId, layer: string, x: number, y: number, width: number, height: number): Int32Array => ext.kit2d_get(map, layer, x, y, width, height).map((n) => (n < 0 ? -1 : n & 0xfffff)),
  /** Puts a tile somewhere, or takes it away with null. It is seen in the same step. */
  put: (map: EntityId, layer: string, x: number, y: number, tile: number | Cell | null): void => ext.kit2d_put(map, layer, Int32Array.of(x, y, number(tile, namesOf(map), "this map"))),
  /** The same tile everywhere in an area. */
  fill(map: EntityId, layer: string, x: number, y: number, width: number, height: number, tile: number | Cell | null): void {
    const n = number(tile, namesOf(map), "this map"), all = new Int32Array(width * height * 3);
    for (let i = 0; i < width * height; ++i) all[i * 3] = x + (i % width), all[i * 3 + 1] = y + Math.floor(i / width), all[i * 3 + 2] = n;
    ext.kit2d_put(map, layer, all);
  },
  /** Makes cells part of a terrain, or empty with null; those around change with them. */
  paint: (map: EntityId, layer: string, at: readonly Pair[], terrain: string | null): void => ext.kit2d_paint(map, layer, cells(at), terrain ?? ""),
  /** The cell at a place in the world, such as under the mouse, */
  cellAt(ctx: StepContext, map: EntityId, x: number, y: number): [x: number, y: number] {
    const m = ctx.worldMatrix(map), dx = x - m[12], dy = y - m[13], det = m[0] * m[5] - m[4] * m[1];
    const n = ext.kit2d_cellAt(map, (dx * m[5] - dy * m[4]) / det, (dy * m[0] - dx * m[1]) / det);
    return [n[0]!, n[1]!];
  },
  /** and the place in the world where its middle is. */
  middle(ctx: StepContext, map: EntityId, x: number, y: number): [x: number, y: number] {
    const n = ext.kit2d_middle(map, x, y), m = ctx.worldMatrix(map);
    return [m[0] * n[0]! + m[4] * n[1]! + m[12], m[1] * n[0]! + m[5] * n[1]! + m[13]];
  },
  solid: (map: EntityId, x: number, y: number, layers: readonly string[] = []): boolean => ext.kit2d_solid(map, layers.join("\n"), x, y),
  /** Lines around what is solid, as the entity of the map sees them, with that on their left: for chains of a physics package. */
  outlines(map: EntityId, o: { layers?: readonly string[]; /** Only these cells: x, y, width and height. */ box?: readonly [number, number, number, number] } = {}): { points: [number, number][]; closed: boolean }[] {
    const n = ext.kit2d_outlines(map, (o.layers ?? []).join("\n"), Int32Array.from(o.box ?? [])), out: { points: [number, number][]; closed: boolean }[] = [];
    for (let i = 0; i < n.length;) {
      const count = Math.abs(n[i]!), points: [number, number][] = [];
      for (let k = 0; k < count; ++k) points.push([n[i + 1 + k * 2]!, n[i + 2 + k * 2]!]);
      out.push({ points, closed: n[i]! < 0 }), i += 1 + count * 2;
    }
    return out;
  },
  /** The cheapest way from cell to cell, both included, or null. */
  way(map: EntityId, from: Pair, to: Pair, o: WayOptions = {}): { cells: [number, number][]; cost: number; complete: boolean } | null {
    const costs = o.costs && Object.fromEntries(Object.entries(o.costs).map(([k, v]) => [k, v === Infinity ? null : v]));
    const n = ext.kit2d_way(map, (o.layers ?? []).join("\n"), from[0], from[1], to[0], to[1], JSON.stringify({ ...(o.diagonal !== undefined && { diagonal: o.diagonal }), ...(o.empty !== undefined && { empty: o.empty }), ...(o.near && { near: true }), ...(costs && { costs }), ...(o.closed && { closed: o.closed }) }));
    if (!n.length) return null;
    const out: [number, number][] = [];
    for (let i = 2; i < n.length; i += 2) out.push([n[i]!, n[i + 1]!]);
    return { cells: out, cost: n[1]!, complete: n[0] === 1 };
  },
  /** Shows, hides or fades a layer, or moves it to the front. */
  setLayer: (map: EntityId, layer: string, o: { z?: number; alpha?: number; visible?: boolean }): void => ext.kit2d_setLayer(map, layer, Float32Array.of(o.z ?? NaN, o.alpha ?? NaN, o.visible === undefined ? NaN : Number(o.visible))),
};
