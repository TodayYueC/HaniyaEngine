/** From what a game says of its pictures to what the operators of the library take. */
import { asset, type ContentNode, type GeneratorContext } from "@haniya/engine";
import { asepriteImage, asepriteSheet } from "./aseprite";

export type Pair = readonly [x: number, y: number];
export interface PictureOptions {
  /** An image: asset.texture(path), gen.image(canvas) or defineAsset. */
  picture: ContentNode;
  /** Its normals, as large and in the same places: x to the right, y up. */
  normals?: ContentNode;
  /** The size of cells it is cut into, named name/0, name/1 and so on, row by row. */
  grid?: Pair;
  /** Pixels around all cells, */ margin?: number;
  /** and between them. */ spacing?: number;
  /** Only so many cells. */ count?: number;
  /** Parts of it with names of their own, in pixels from the upper left corner. */
  parts?: Readonly<Record<string, { x: number; y: number; width: number; height: number; pivot?: Pair }>>;
  /** What of it lies at the entity, from 0, 0 for the lower left corner to 1, 1; the middle by default. */
  pivot?: Pair;
  /** What keeps its size when Sprite.size stretches it, in pixels: all sides, or left, top, right and bottom. */
  border?: number | readonly [left: number, top: number, right: number, bottom: number];
}
export type Clips = Readonly<Record<string, ClipOptions>>;
export interface ClipOptions {
  /** Names of pictures; or that of a grid, for all its cells, with `cells`. */
  images: readonly string[] | string;
  /** Which cells of the grid, such as [0, 1, 2, 1] or "0-7". */
  cells?: readonly number[] | string;
  /** Pictures in a second, 10 by default; */ fps?: number;
  /** or how long each is seen, in seconds. */ seconds?: readonly number[];
  /** True by default. "pingpong" goes back again. */
  loop?: boolean | "pingpong";
  /** What kit2d.Cue tells when a picture begins: { 3: "step" }. */
  cues?: Readonly<Record<number, string>>;
}
export interface AtlasOptions {
  /** By name; an image alone is one picture. A file that Aseprite exported (JSON with an array or hash, and its tags as clips) is { aseprite: "Art/hero.json" }. */
  pictures: Readonly<Record<string, ContentNode | PictureOptions | { aseprite: string; pivot?: Pair; normals?: ContentNode; picture?: ContentNode }>>;
  clips?: Clips;
  /** Pixels in one unit of the world, 16 by default. */
  pixels?: number;
  /** "pixels" keeps every pixel a sharp square at any size, "smooth" is for painted art. */
  filter?: "pixels" | "smooth";
  /** Cuts empty edges away, true by default. Where things are does not change by it. */
  trim?: boolean;
  /** Pixels kept free around each picture: 2, or 4 for "smooth". More allow it to be drawn smaller before it flickers. */
  around?: number;
  /** The largest side of a page; more go on another one. 4096 by default. */
  largest?: number;
  /** "blend" by default. "mask" has no half transparent pixels and is quicker: its order comes from z alone. */
  alpha?: "blend" | "mask";
}
export interface Spec { inputs: ContentNode[]; spec: Record<string, unknown>; normals: ContentNode[]; }

const isNode = (v: object): v is ContentNode => "op" in v && "key" in v;
const cellsOf = (cells: ClipOptions["cells"], where: string): number[] => {
  if (cells === undefined) throw new RangeError(`${where}: "images" names a grid, so "cells" says which of it, such as [0, 1, 2] or "0-7"`);
  if (typeof cells !== "string") return [...cells];
  return cells.split(",").flatMap((part) => {
    const m = /^\s*(\d+)\s*(?:-\s*(\d+))?\s*$/.exec(part);
    if (!m) throw new RangeError(`${where}: cells "${cells}" is no list such as "0-3,5"`);
    const a = Number(m[1]), b = Number(m[2] ?? m[1]), step = a <= b ? 1 : -1;
    return Array.from({ length: Math.abs(b - a) + 1 }, (_, i) => a + i * step);
  });
};

/** What the library knows as a clip. */
export function clipOf(name: string, o: ClipOptions): { name: string; images: string[]; seconds: number[]; loop: boolean; cues?: Record<string, string> } {
  const where = `clip "${name}"`;
  let images = typeof o.images === "string" ? cellsOf(o.cells, where).map((i) => `${o.images as string}/${i}`) : [...o.images];
  if (!images.length) throw new RangeError(`${where} has no pictures`);
  if (o.seconds && o.seconds.length !== images.length) throw new RangeError(`${where} has ${images.length} pictures and ${o.seconds.length} times`);
  if (o.fps !== undefined && !(o.fps > 0)) throw new RangeError(`${where}: fps is ${o.fps}`);
  let seconds = o.seconds ? [...o.seconds] : images.map(() => 1 / (o.fps ?? 10));
  if (seconds.some((s) => !(s > 0))) throw new RangeError(`${where}: every picture is seen for more than 0 seconds`);
  if (o.loop === "pingpong" && images.length > 2) images = [...images, ...images.slice(1, -1).reverse()], seconds = [...seconds, ...seconds.slice(1, -1).reverse()];
  return { name, images, seconds, loop: o.loop !== false, ...(o.cues && { cues: { ...o.cues } }) };
}

/** Runs inside of a generator, because files may say what is in it. */
export function specOf(g: GeneratorContext, o: AtlasOptions, tile = false): Spec {
  const inputs: ContentNode[] = [], bumps: ContentNode[] = [], pictures: Record<string, unknown>[] = [], clips = [], bumpOf: Record<string, number> = {};
  const add = (node: ContentNode, normals?: ContentNode): number => {
    if (normals) bumpOf[inputs.length] = bumps.length, bumps.push(normals);
    return inputs.push(node) - 1;
  };
  for (const [name, p] of Object.entries(o.pictures)) {
    if (!tile && name.includes("/")) throw new RangeError(`picture "${name}": the names of a grid have the "/"`);
    if (isNode(p)) { pictures.push({ name, input: add(p), tile }); continue; }
    if ("aseprite" in p) {
      const text = g.readText(p.aseprite), sheet = asepriteSheet(text, name, p.aseprite);
      pictures.push({ name, input: add(p.picture ?? asset.texture(asepriteImage(text, p.aseprite), { compress: "none" }), p.normals), frames: sheet.frames, ...(p.pivot && { pivot: p.pivot }), ...(sheet.border && { border: sheet.border }) });
      clips.push(...sheet.clips);
      continue;
    }
    const border = p.border === undefined ? undefined : typeof p.border === "number" ? [p.border, p.border, p.border, p.border] : p.border;
    pictures.push({
      name, input: add(p.picture, p.normals), tile, ...(p.pivot && { pivot: p.pivot }), ...(border && { border }), ...(p.grid && { grid: p.grid, margin: p.margin ?? 0, spacing: p.spacing ?? 0, count: p.count ?? 0 }),
      ...(p.parts && { frames: Object.entries(p.parts).map(([part, r]) => ({ name: part ? `${name}/${part}` : name, x: r.x, y: r.y, w: r.width, h: r.height, ...(r.pivot && { pivot: r.pivot }) })) }),
    });
  }
  if (!inputs.length) throw new RangeError("an atlas needs a picture");
  for (const [name, clip] of Object.entries(o.clips ?? {})) clips.push(clipOf(name, clip));
  const normals = Object.fromEntries(Object.entries(bumpOf).map(([input, at]) => [input, inputs.length + at]));
  return {
    inputs, normals: bumps,
    spec: { inputs: inputs.length, pictures, clips, normals, unit: 1 / (o.pixels ?? 16), around: o.around ?? (o.filter === "smooth" ? 4 : 2), largest: o.largest ?? 4096, trim: o.trim ?? true },
  };
}
