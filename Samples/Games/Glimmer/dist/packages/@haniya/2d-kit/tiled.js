import { asset } from "@haniya/engine";
import { bytesOf, inflate } from "./unpack";
import { fromXml } from "./xml";
const read = (text, path) => {
  if (/\.(tsx|tmx|xml)$/i.test(path) || text.trimStart().startsWith("<")) return fromXml(text, path);
  try {
    return JSON.parse(text);
  } catch (e) {
    throw new SyntaxError(`${path}: ${e.message}`);
  }
};
const beside = (path, name) => {
  const out = path.split("/").slice(0, -1);
  for (const part of name.replaceAll("\\", "/").split("/")) if (part === "..") out.pop();
  else if (part !== ".") out.push(part);
  return out.join("/");
};
const own = (o) => Object.fromEntries((o.properties ?? []).map((p) => [p.name, p.value]));
function tiledSet(text, path, name) {
  let set = read(text, path);
  if (set.layers || name !== void 0) {
    const found = (set.tilesets ?? []).filter((t) => !t.source && (name === void 0 || t.name === name));
    if (found.length !== 1) throw new RangeError(`${path} has ${found.length ? 'several tile sets of its own; say which with "name"' : `no tile set ${name === void 0 ? "of its own" : `"${name}"`}`}`);
    set = found[0];
  }
  const w = set.tilewidth, h = set.tileheight, tiles = {};
  const images = /* @__PURE__ */ new Map();
  for (const t of set.tiles ?? []) {
    const { solid, opaque, ...data } = own(t), info = {};
    if (solid !== void 0) info.solid = Boolean(solid);
    if (opaque !== void 0) info.opaque = Boolean(opaque);
    if (t.class ?? t.type) info.kind = String(t.class ?? t.type);
    if (Object.keys(data).length) info.data = data;
    if (t.animation) info.animation = t.animation.map((f) => ({ tile: f.tileid, seconds: f.duration / 1e3 }));
    if (t.image) images.set(t.id, { picture: asset.texture(beside(path, t.image), { compress: "none" }), x: t.x ?? 0, y: t.y ?? 0, width: t.width ?? t.imagewidth, height: t.height ?? t.imageheight });
    const shapes = t.objectgroup?.objects ?? [];
    if (shapes.length > 1) throw new RangeError(`${path}: tile ${t.id} has ${shapes.length} collision shapes; draw them as one polygon`);
    for (const s of shapes) {
      const tw = t.image ? t.width ?? t.imagewidth : w, th = t.image ? t.height ?? t.imageheight : h;
      const turn = (s.rotation ?? 0) * (Math.PI / 180), place = (x, y) => [(s.x + x * Math.cos(turn) - y * Math.sin(turn)) / tw, 1 - (s.y + x * Math.sin(turn) + y * Math.cos(turn)) / th];
      const sw = s.width ?? 0, sh = s.height ?? 0;
      const points = s.polygon ? s.polygon.map((p) => place(p.x, p.y)) : s.ellipse ? Array.from({ length: 16 }, (_, i) => place(sw / 2 * (1 + Math.cos(i * Math.PI / 8)), sh / 2 * (1 + Math.sin(i * Math.PI / 8)))) : [place(0, 0), place(sw, 0), place(sw, sh), place(0, sh)];
      info.solid ??= true;
      if (s.polygon || s.ellipse || turn || sw < tw || sh < th) info.shape = points;
    }
    tiles[t.id] = info;
  }
  const terrains = {};
  for (const ws of set.wangsets ?? []) {
    if (ws.type === "corner") continue;
    for (const [i, color] of (ws.colors ?? []).entries()) {
      const masks = {};
      for (const t of ws.wangtiles ?? []) {
        const id = typeof t.wangid === "string" ? t.wangid.split(",").map(Number) : t.wangid;
        if (!id.includes(i + 1) && !(id.every((c) => !c) && ws.colors.length === 1)) continue;
        (masks[id.reduce((m, c, bit) => m | (c === i + 1 ? 1 << bit : 0), 0)] ??= []).push(t.tileid);
      }
      if (Object.keys(masks).length) terrains[color.name] = { tiles: masks };
    }
  }
  return {
    ...set.image && { image: asset.texture(beside(path, set.image), { compress: "none" }) },
    options: { grid: [w, h], margin: set.margin ?? 0, spacing: set.spacing ?? 0, count: set.tilecount ?? 0, tiles, terrains, ...images.size && { images } }
  };
}
function numbers(data, encoding, compression, path) {
  if (data === void 0) throw new RangeError(`${path}: a layer has one element for each tile; choose CSV as the format of its layers`);
  if (Array.isArray(data)) return Uint32Array.from(data);
  if (encoding === "csv" || encoding === void 0) return Uint32Array.from(String(data).split(",").map(Number));
  if (encoding !== "base64") throw new RangeError(`${path}: layers with encoding "${encoding}" are unknown`);
  if (compression && compression !== "zlib" && compression !== "gzip") throw new RangeError(`${path}: its layers are packed with ${compression}; choose CSV, or base64 with zlib or gzip, in the properties of the map`);
  const packed = bytesOf(String(data)), bytes = compression ? inflate(packed) : packed;
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  return Uint32Array.from({ length: bytes.length >> 2 }, (_, i) => view.getUint32(i * 4, true));
}
function tiledMap(text, path, pixels, setOf) {
  const map = read(text, path), w = map.tilewidth, h = map.tileheight, sets = [], firsts = [];
  if (!map.layers) throw new TypeError(`${path} is no map of Tiled`);
  const shape = { orthogonal: "square", isometric: "isometric", hexagonal: "hexagonal", staggered: "hexagonal" }[map.orientation];
  if (!shape || map.staggeraxis === "x") throw new RangeError(`${path}: maps that are ${map.orientation}${map.staggeraxis === "x" ? " with columns that are shifted" : ""} are unknown; use rows (stagger axis Y)`);
  for (const t of map.tilesets) firsts.push(t.firstgid), sets.push(setOf(t.source && beside(path, t.source), t.name ?? ""));
  const unit = 1 / pixels, layers = [], objects = [];
  const rows = map.infinite ? 0 : map.height;
  const cell = (gid) => {
    const id = gid & 268435455;
    if (!id) return null;
    let i = firsts.length - 1;
    while (i > 0 && firsts[i] > id) --i;
    return { set: sets[i], tile: id - firsts[i], flipX: (gid & 2147483648) !== 0, flipY: (gid & 1073741824) !== 0, swap: (gid & 536870912) !== 0 };
  };
  const up = (y) => shape === "isometric" ? -1 - y : rows - 1 - y;
  let z = 0;
  const walk = (list, alpha, visible, dx, dy, group) => {
    for (const l of list) {
      const a = alpha * (l.opacity ?? 1), v = visible && (l.visible ?? true) !== false && l.visible !== 0, x = dx + (l.offsetx ?? 0), y = dy + (l.offsety ?? 0), name = group + l.name;
      if (l.type === "group") walk(l.layers ?? [], a, v, x, y, `${name}/`);
      else if (l.type === "tilelayer") {
        const chunks = l.chunks ?? [{ x: 0, y: 0, width: l.width, height: l.height, data: l.data }], cells = [];
        for (const c of chunks) {
          const n = numbers(c.data, l.encoding, l.compression, path);
          for (let i = 0; i < n.length; ++i) if (n[i]) cells.push([c.x + i % c.width, up(c.y + Math.floor(i / c.width)), cell(n[i])]);
        }
        const { z: at, ...data } = own(l);
        layers.push({ name, cells, alpha: a, visible: v, z: typeof at === "number" ? at : z });
        void data;
        z += 0.01;
      } else if (l.type === "imagelayer") {
        const iw = l.imagewidth ?? 0, ih = l.imageheight ?? 0;
        objects.push({ layer: name, name, kind: "image", at: [(x + iw / 2) * unit, (rows * h - y - ih / 2) * unit], size: [iw * unit, ih * unit], data: { ...own(l), image: beside(path, String(l.image ?? "")) } });
      } else if (l.type === "objectgroup")
        for (const o of l.objects ?? []) {
          const place = (px, py) => shape === "isometric" ? [(px - py) / h * (w / 2) * unit, -(px + py) / h * (h / 2) * unit] : [(px + x) * unit, (rows * (shape === "square" ? h : 0) - py - y) * unit];
          const gid = o.gid, ow = o.width ?? 0, oh = o.height ?? 0;
          objects.push({
            layer: name,
            name: String(o.name ?? ""),
            kind: String(o.class || o.type || ""),
            id: o.id,
            at: place(o.x, o.y),
            size: [ow * unit, oh * unit],
            angle: -(o.rotation ?? 0) * Math.PI / 180,
            data: own(o),
            // Rectangles have their upper left corner there, pictures their lower left one; at is the middle of both.
            ...!o.polygon && !o.polyline && !o.point && !o.text && { at: place(o.x + ow / 2, o.y + (gid ? -oh / 2 : oh / 2)) },
            ...(o.polygon ?? o.polyline) && { points: (o.polygon ?? o.polyline).map((p) => place(o.x + p.x, o.y + p.y)), closed: o.polygon !== void 0 },
            ...o.ellipse && { ellipse: true },
            ...gid && { tile: cell(gid) },
            ...o.text && { text: String(o.text.text ?? "") }
          });
        }
    }
  };
  walk(map.layers, 1, true, 0, 0, "");
  return { cell: [w * unit, h * unit], shape, ...shape === "hexagonal" && { side: (map.hexsidelength ?? 0) * unit, stagger: ((map.staggerindex === "even" ? 0 : 1) + (rows - 1)) % 2 }, sets, layers, objects };
}
export {
  beside,
  tiledMap,
  tiledSet
};
