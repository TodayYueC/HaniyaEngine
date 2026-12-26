import { Canvas } from "@haniya/engine";
import { Sprite } from "./packages/@haniya/2d-kit/index.js";
const halfHeight = (ctx) => Math.max(360, 540 * ctx.input.height / Math.max(1, ctx.input.width));
const GOLD = [1, 0.78, 0.36, 1], PAPER = [0.95, 0.92, 0.86, 1], DIM = [0.6, 0.57, 0.66, 1];
const pictures = /* @__PURE__ */ new Map(), labels = /* @__PURE__ */ new Map();
function image(ctx, key, name, x = 0, y = 0, z = 0, size = [0, 0], color = [1, 1, 1, 1]) {
  let p = pictures.get(key);
  if (!p) {
    if (!name) return;
    const e = ctx.spawn();
    ctx.setTransform(e, { position: [x, y, z] });
    ctx.add(e, Canvas, { layer: Math.round(z * 10) });
    ctx.add(e, Sprite, { image: name, layers: 2, size: [...size], color });
    pictures.set(key, p = { e, step: ctx.tick, now: "" });
    return;
  }
  const now = `${name}|${x}|${y}|${z}|${size.join()}|${color.join()}`;
  if (now === p.now || p.step === ctx.tick) return;
  p.now = now;
  ctx.setTransform(p.e, { position: [x, y, z] });
  ctx.set(p.e, Sprite, { image: name ?? "", size: [...size], color });
}
function label(ctx, key, text, x = 0, y = 0, size = 22, options = {}) {
  let l = labels.get(key);
  if (!l) {
    if (!text) return;
    const e = ctx.spawn();
    ctx.add(e, Canvas, { layer: Math.round((options.z ?? 2) * 10) });
    labels.set(key, l = { e, now: "" });
  }
  const now = `${text}|${x}|${y}|${size}|${options.align}|${options.color?.join()}`;
  if (now === l.now) return;
  l.now = now;
  ctx.setTransform(l.e, { position: [x, y, options.z ?? 2] });
  ctx.setLabel(l.e, { text: text ?? "", size, align: options.align ?? "center", baseline: "middle", color: options.color ?? PAPER, layers: 2, outline: { width: Math.min(3, size / 8), color: [6e-3, 4e-3, 0.012, 0.9] }, ...options.maxWidth && { maxWidth: options.maxWidth } });
}
export {
  DIM,
  GOLD,
  PAPER,
  halfHeight,
  image,
  label
};
