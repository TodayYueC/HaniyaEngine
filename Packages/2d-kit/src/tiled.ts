/** Tile sets and maps from Tiled: .tsj, .tmj and .json, or .tsx and .tmx. */
import { asset, type ContentNode } from "@haniya/engine";
import type { MapLayer, MapObject, MapOptions, SetOptions, Terrain, TileInfo } from "./tiles";
import { bytesOf, inflate } from "./unpack";
import { fromXml } from "./xml";

type Json = Record<string, any>;  // As the file has it.
const read = (text: string, path: string): Json => {
  if (/\.(tsx|tmx|xml)$/i.test(path) || text.trimStart().startsWith("<")) return fromXml(text, path);
  try { return JSON.parse(text) as Json; } catch (e) { throw new SyntaxError(`${path}: ${(e as Error).message}`); }
};
export const beside = (path: string, name: string): string => {
  const out: string[] = path.split("/").slice(0, -1);
  for (const part of name.replaceAll("\\", "/").split("/")) if (part === "..") out.pop(); else if (part !== ".") out.push(part);
  return out.join("/");
};
const own = (o: Json): Record<string, unknown> => Object.fromEntries(((o.properties ?? []) as Json[]).map((p) => [p.name as string, p.value as unknown]));

/** A tile set of its own, or, with a name, one inside of a map. */
export function tiledSet(text: string, path: string, name?: string): { image?: ContentNode; options: Pick<SetOptions, "grid" | "margin" | "spacing" | "count" | "tiles" | "terrains"> & { images?: Map<number, { picture: ContentNode; x: number; y: number; width: number; height: number }> } } {
  let set = read(text, path);
  if (set.layers || name !== undefined) {
    const found = ((set.tilesets ?? []) as Json[]).filter((t) => !t.source && (name === undefined || t.name === name));
    if (found.length !== 1) throw new RangeError(`${path} has ${found.length ? "several tile sets of its own; say which with \"name\"" : `no tile set ${name === undefined ? "of its own" : `"${name}"`}`}`);
    set = found[0]!;
  }
  const w = set.tilewidth as number, h = set.tileheight as number, tiles: Record<number, TileInfo> = {};
  const images = new Map<number, { picture: ContentNode; x: number; y: number; width: number; height: number }>();
  for (const t of (set.tiles ?? []) as Json[]) {
    const { solid, opaque, ...data } = own(t), info: { -readonly [K in keyof TileInfo]: TileInfo[K] } = {};
    if (solid !== undefined) info.solid = Boolean(solid);
    if (opaque !== undefined) info.opaque = Boolean(opaque);
    if (t.class ?? t.type) info.kind = String(t.class ?? t.type);
    if (Object.keys(data).length) info.data = data as never;
    if (t.animation) info.animation = (t.animation as Json[]).map((f) => ({ tile: f.tileid as number, seconds: (f.duration as number) / 1000 }));
    if (t.image) images.set(t.id as number, { picture: asset.texture(beside(path, t.image as string), { compress: "none" }), x: t.x ?? 0, y: t.y ?? 0, width: t.width ?? t.imagewidth, height: t.height ?? t.imageheight });
    const shapes = (t.objectgroup?.objects ?? []) as Json[];
    if (shapes.length > 1) throw new RangeError(`${path}: tile ${t.id} has ${shapes.length} collision shapes; draw them as one polygon`);
    for (const s of shapes) {
      const tw = (t.image ? t.width ?? t.imagewidth : w) as number, th = (t.image ? t.height ?? t.imageheight : h) as number;
      const turn = ((s.rotation ?? 0) as number) * (Math.PI / 180), place = (x: number, y: number): [number, number] => [((s.x as number) + x * Math.cos(turn) - y * Math.sin(turn)) / tw, 1 - ((s.y as number) + x * Math.sin(turn) + y * Math.cos(turn)) / th];
      const sw = (s.width ?? 0) as number, sh = (s.height ?? 0) as number;
      const points = s.polygon ? (s.polygon as { x: number; y: number }[]).map((p) => place(p.x, p.y))
        : s.ellipse ? Array.from({ length: 16 }, (_, i) => place(sw / 2 * (1 + Math.cos(i * Math.PI / 8)), sh / 2 * (1 + Math.sin(i * Math.PI / 8)))) : [place(0, 0), place(sw, 0), place(sw, sh), place(0, sh)];
      info.solid ??= true;
      if (s.polygon || s.ellipse || turn || sw < tw || sh < th) info.shape = points;
    }
    tiles[t.id as number] = info;
  }
  // Terrains of edges, and of edges and corners. Those of corners alone belong to no cell, and are left to Tiled.
  const terrains: Record<string, Terrain> = {};
  for (const ws of (set.wangsets ?? []) as Json[]) {
    if (ws.type === "corner") continue;
    for (const [i, color] of ((ws.colors ?? []) as Json[]).entries()) {
      const masks: Record<number, number[]> = {};
      for (const t of (ws.wangtiles ?? []) as Json[]) {
        const id = (typeof t.wangid === "string" ? t.wangid.split(",").map(Number) : t.wangid) as number[];
        if (!id.includes(i + 1) && !(id.every((c) => !c) && ws.colors.length === 1)) continue;
        (masks[id.reduce((m, c, bit) => m | (c === i + 1 ? 1 << bit : 0), 0)] ??= []).push(t.tileid as number);
      }
      if (Object.keys(masks).length) terrains[color.name as string] = { tiles: masks };
    }
  }
  return {
    ...(set.image && { image: asset.texture(beside(path, set.image as string), { compress: "none" }) }),
    options: { grid: [w, h], margin: set.margin ?? 0, spacing: set.spacing ?? 0, count: set.tilecount ?? 0, tiles, terrains, ...(images.size && { images }) },
  };
}

function numbers(data: unknown, encoding: string | undefined, compression: string | undefined, path: string): Uint32Array {
  if (data === undefined) throw new RangeError(`${path}: a layer has one element for each tile; choose CSV as the format of its layers`);
  if (Array.isArray(data)) return Uint32Array.from(data as number[]);
  if (encoding === "csv" || encoding === undefined) return Uint32Array.from(String(data).split(",").map(Number));
  if (encoding !== "base64") throw new RangeError(`${path}: layers with encoding "${encoding}" are unknown`);
  if (compression && compression !== "zlib" && compression !== "gzip") throw new RangeError(`${path}: its layers are packed with ${compression}; choose CSV, or base64 with zlib or gzip, in the properties of the map`);
  const packed = bytesOf(String(data)), bytes = compression ? inflate(packed) : packed;
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  return Uint32Array.from({ length: bytes.length >> 2 }, (_, i) => view.getUint32(i * 4, true));
}

/** cellOf turns a tile of a set of the file into what a cell holds. */
export function tiledMap(text: string, path: string, pixels: number, setOf: (source: string | undefined, name: string) => string): MapOptions & { sets: string[] } {
  const map = read(text, path), w = map.tilewidth as number, h = map.tileheight as number, sets: string[] = [], firsts: number[] = [];
  if (!map.layers) throw new TypeError(`${path} is no map of Tiled`);
  const shape = ({ orthogonal: "square", isometric: "isometric", hexagonal: "hexagonal", staggered: "hexagonal" } as const)[map.orientation as string];
  if (!shape || map.staggeraxis === "x") throw new RangeError(`${path}: maps that are ${map.orientation}${map.staggeraxis === "x" ? " with columns that are shifted" : ""} are unknown; use rows (stagger axis Y)`);
  for (const t of map.tilesets as Json[]) firsts.push(t.firstgid as number), sets.push(setOf(t.source && beside(path, t.source as string), (t.name ?? "") as string));
  const unit = 1 / pixels, layers: MapLayer[] = [], objects: MapObject[] = [];
  const rows = (map.infinite ? 0 : map.height) as number;
  const cell = (gid: number) => {
    const id = gid & 0x0fffffff;
    if (!id) return null;
    let i = firsts.length - 1;
    while (i > 0 && firsts[i]! > id) --i;
    return { set: sets[i]!, tile: id - firsts[i]!, flipX: (gid & 0x80000000) !== 0, flipY: (gid & 0x40000000) !== 0, swap: (gid & 0x20000000) !== 0 };
  };
  // Rows of Tiled go down from the top; those here go up from the bottom. An isometric map keeps its corner on top.
  const up = (y: number) => (shape === "isometric" ? -1 - y : rows - 1 - y);
  let z = 0;
  const walk = (list: Json[], alpha: number, visible: boolean, dx: number, dy: number, group: string) => {
    for (const l of list) {
      const a = alpha * ((l.opacity ?? 1) as number), v = visible && (l.visible ?? true) !== false && l.visible !== 0, x = dx + ((l.offsetx ?? 0) as number), y = dy + ((l.offsety ?? 0) as number), name = group + (l.name as string);
      if (l.type === "group") walk((l.layers ?? []) as Json[], a, v, x, y, `${name}/`);
      else if (l.type === "tilelayer") {
        const chunks = (l.chunks ?? [{ x: 0, y: 0, width: l.width, height: l.height, data: l.data }]) as Json[], cells: MapLayer["cells"] = [];
        for (const c of chunks) {
          const n = numbers(c.data, l.encoding as string, l.compression as string, path);
          for (let i = 0; i < n.length; ++i) if (n[i]) cells.push([c.x + (i % c.width), up(c.y + Math.floor(i / c.width)), cell(n[i]!)!]);
        }
        const { z: at, ...data } = own(l);
        layers.push({ name, cells, alpha: a, visible: v, z: typeof at === "number" ? at : z });
        void data;
        z += 0.01;
      } else if (l.type === "imagelayer") {
        // One picture, for a Sprite or a background of the game's own.
        const iw = (l.imagewidth ?? 0) as number, ih = (l.imageheight ?? 0) as number;
        objects.push({ layer: name, name, kind: "image", at: [(x + iw / 2) * unit, (rows * h - y - ih / 2) * unit], size: [iw * unit, ih * unit], data: { ...(own(l) as Record<string, string>), image: beside(path, String(l.image ?? "")) } });
      } else if (l.type === "objectgroup")
        for (const o of (l.objects ?? []) as Json[]) {
          const place = (px: number, py: number): [number, number] => (shape === "isometric" ? [((px - py) / h) * (w / 2) * unit, (-(px + py) / h) * (h / 2) * unit] : [(px + x) * unit, ((rows * (shape === "square" ? h : 0)) - py - y) * unit]);
          const gid = o.gid as number | undefined, ow = (o.width ?? 0) as number, oh = (o.height ?? 0) as number;
          objects.push({
            layer: name, name: String(o.name ?? ""), kind: String(o.class || o.type || ""), id: o.id as number, at: place(o.x as number, o.y as number), size: [ow * unit, oh * unit], angle: (-((o.rotation ?? 0) as number) * Math.PI) / 180, data: own(o) as never,
            // Rectangles have their upper left corner there, pictures their lower left one; at is the middle of both.
            ...(!o.polygon && !o.polyline && !o.point && !o.text && { at: place((o.x as number) + ow / 2, (o.y as number) + (gid ? -oh / 2 : oh / 2)) }),
            ...((o.polygon ?? o.polyline) && { points: ((o.polygon ?? o.polyline) as { x: number; y: number }[]).map((p) => place((o.x as number) + p.x, (o.y as number) + p.y)), closed: o.polygon !== undefined }),
            ...(o.ellipse && { ellipse: true }), ...(gid && { tile: cell(gid)! }), ...(o.text && { text: String((o.text as Json).text ?? "") }),
          });
        }
    }
  };
  walk(map.layers as Json[], 1, true, 0, 0, "");
  return { cell: [w * unit, h * unit], shape, ...(shape === "hexagonal" && { side: ((map.hexsidelength ?? 0) as number) * unit, stagger: ((map.staggerindex === "even" ? 0 : 1) + (rows - 1)) % 2 as 0 | 1 }), sets, layers, objects };
}
