import { asset } from "@haniya/engine";
import { asepriteImage, asepriteSheet } from "./aseprite";
const isNode = (v) => "op" in v && "key" in v;
const cellsOf = (cells, where) => {
  if (cells === void 0) throw new RangeError(`${where}: "images" names a grid, so "cells" says which of it, such as [0, 1, 2] or "0-7"`);
  if (typeof cells !== "string") return [...cells];
  return cells.split(",").flatMap((part) => {
    const m = /^\s*(\d+)\s*(?:-\s*(\d+))?\s*$/.exec(part);
    if (!m) throw new RangeError(`${where}: cells "${cells}" is no list such as "0-3,5"`);
    const a = Number(m[1]), b = Number(m[2] ?? m[1]), step = a <= b ? 1 : -1;
    return Array.from({ length: Math.abs(b - a) + 1 }, (_, i) => a + i * step);
  });
};
function clipOf(name, o) {
  const where = `clip "${name}"`;
  let images = typeof o.images === "string" ? cellsOf(o.cells, where).map((i) => `${o.images}/${i}`) : [...o.images];
  if (!images.length) throw new RangeError(`${where} has no pictures`);
  if (o.seconds && o.seconds.length !== images.length) throw new RangeError(`${where} has ${images.length} pictures and ${o.seconds.length} times`);
  if (o.fps !== void 0 && !(o.fps > 0)) throw new RangeError(`${where}: fps is ${o.fps}`);
  let seconds = o.seconds ? [...o.seconds] : images.map(() => 1 / (o.fps ?? 10));
  if (seconds.some((s) => !(s > 0))) throw new RangeError(`${where}: every picture is seen for more than 0 seconds`);
  if (o.loop === "pingpong" && images.length > 2) images = [...images, ...images.slice(1, -1).reverse()], seconds = [...seconds, ...seconds.slice(1, -1).reverse()];
  return { name, images, seconds, loop: o.loop !== false, ...o.cues && { cues: { ...o.cues } } };
}
function specOf(g, o, tile = false) {
  const inputs = [], bumps = [], pictures = [], clips = [], bumpOf = {};
  const add = (node, normals2) => {
    if (normals2) bumpOf[inputs.length] = bumps.length, bumps.push(normals2);
    return inputs.push(node) - 1;
  };
  for (const [name, p] of Object.entries(o.pictures)) {
    if (!tile && name.includes("/")) throw new RangeError(`picture "${name}": the names of a grid have the "/"`);
    if (isNode(p)) {
      pictures.push({ name, input: add(p), tile });
      continue;
    }
    if ("aseprite" in p) {
      const text = g.readText(p.aseprite), sheet = asepriteSheet(text, name, p.aseprite);
      pictures.push({ name, input: add(p.picture ?? asset.texture(asepriteImage(text, p.aseprite), { compress: "none" }), p.normals), frames: sheet.frames, ...p.pivot && { pivot: p.pivot }, ...sheet.border && { border: sheet.border } });
      clips.push(...sheet.clips);
      continue;
    }
    const border = p.border === void 0 ? void 0 : typeof p.border === "number" ? [p.border, p.border, p.border, p.border] : p.border;
    pictures.push({
      name,
      input: add(p.picture, p.normals),
      tile,
      ...p.pivot && { pivot: p.pivot },
      ...border && { border },
      ...p.grid && { grid: p.grid, margin: p.margin ?? 0, spacing: p.spacing ?? 0, count: p.count ?? 0 },
      ...p.parts && { frames: Object.entries(p.parts).map(([part, r]) => ({ name: part ? `${name}/${part}` : name, x: r.x, y: r.y, w: r.width, h: r.height, ...r.pivot && { pivot: r.pivot } })) }
    });
  }
  if (!inputs.length) throw new RangeError("an atlas needs a picture");
  for (const [name, clip] of Object.entries(o.clips ?? {})) clips.push(clipOf(name, clip));
  const normals = Object.fromEntries(Object.entries(bumpOf).map(([input, at]) => [input, inputs.length + at]));
  return {
    inputs,
    normals: bumps,
    spec: { inputs: inputs.length, pictures, clips, normals, unit: 1 / (o.pixels ?? 16), around: o.around ?? (o.filter === "smooth" ? 4 : 2), largest: o.largest ?? 4096, trim: o.trim ?? true }
  };
}
export {
  clipOf,
  specOf
};
