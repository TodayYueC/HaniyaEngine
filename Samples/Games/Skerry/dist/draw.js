import { Canvas, CanvasTexture, defineAsset, gen, Lens, MeshInstance } from "@haniya/engine";
const GOLD = [0.96, 0.66, 0.2, 1], PAPER = [0.93, 0.91, 0.86, 1], DIM = [0.62, 0.62, 0.66, 1], RED = [0.78, 0.2, 0.12, 1];
const quad = defineAsset("interface.quad", () => gen.panel({ width: 1, height: 1 }));
const drawings = {
  flat: [4, 4, (c) => {
    c.fillStyle = "#fff";
    c.fillRect(0, 0, 4, 4);
  }],
  /** A bar with soft ends. */
  band: [256, 16, (c) => {
    c.fillStyle = c.createLinearGradient(0, 0, 256, 0).addColorStop(0, "rgba(255,255,255,0)").addColorStop(0.25, "#fff").addColorStop(0.75, "#fff").addColorStop(1, "rgba(255,255,255,0)");
    c.fillRect(0, 0, 256, 16);
  }],
  /** Dark towards the edge of the picture. */
  edge: [256, 256, (c) => {
    c.fillStyle = c.createRadialGradient(128, 128, 60, 128, 128, 182).addColorStop(0, "rgba(255,255,255,0)").addColorStop(1, "#fff");
    c.fillRect(0, 0, 256, 256);
  }],
  drop: [64, 64, (c) => {
    c.fillStyle = "#fff";
    c.beginPath();
    c.moveTo(32, 4);
    c.quadraticCurveTo(54, 32, 52, 44);
    c.quadraticCurveTo(48, 62, 32, 62);
    c.quadraticCurveTo(16, 62, 12, 44);
    c.quadraticCurveTo(10, 32, 32, 4);
    c.fill();
  }],
  ship: [64, 64, (c) => {
    c.fillStyle = "#fff";
    for (const p of [[[4, 42], [60, 42], [50, 58], [14, 58]], [[30, 6], [30, 38], [8, 38]], [[34, 12], [54, 38], [34, 38]]]) {
      c.beginPath();
      p.forEach(([x, y], i) => i ? c.lineTo(x, y) : c.moveTo(x, y));
      c.fill();
    }
  }],
  /** The tower with its light, the sign of the game. */
  tower: [128, 128, (c) => {
    c.fillStyle = "#fff";
    for (const p of [[[48, 118], [80, 118], [73, 46], [55, 46]], [[50, 42], [78, 42], [78, 38], [50, 38]], [[56, 35], [72, 35], [72, 20], [56, 20]], [[52, 17], [76, 17], [64, 6]], [[80, 24], [124, 10], [124, 42], [80, 31]], [[48, 24], [4, 10], [4, 42], [48, 31]]]) {
      c.beginPath();
      p.forEach(([x, y], i) => i ? c.lineTo(x, y) : c.moveTo(x, y));
      c.fill();
    }
  }]
};
const materials = /* @__PURE__ */ new Map(), pictures = /* @__PURE__ */ new Map(), labels = /* @__PURE__ */ new Map();
let face, shown = 720;
function spawnInterface(ctx) {
  face = ctx.spawn({ member: "interface camera" });
  ctx.setTransform(face, { position: [0, 0, 10] });
  ctx.add(face, Lens, { orthographic: true, height: 720, near: 0.1, far: 20, order: 1, layers: 2 });
}
const halfHeight = (ctx) => Math.max(360, 540 * ctx.input.height / Math.max(1, ctx.input.width));
const halfWidth = (ctx) => halfHeight(ctx) * ctx.input.width / Math.max(1, ctx.input.height) || 640;
function fitInterface(ctx) {
  const height = halfHeight(ctx) * 2;
  if (height !== shown) ctx.set(face, Lens, { height: shown = height });
}
function material(ctx, name) {
  let m = materials.get(name);
  if (!m) {
    const [w, h, draw] = drawings[name], c = new CanvasTexture(w, h);
    draw(c);
    m = ctx.createMaterial({ name: `interface.${name}`, baseTexture: ctx.createTexture(c), unlit: true, alpha: "blend" });
    materials.set(name, m);
  }
  return m;
}
function image(ctx, key, name, x = 0, y = 0, w = 0, h = 0, color = [1, 1, 1, 1], order = 0) {
  let p = pictures.get(key);
  if (!p) {
    if (!name) return;
    const e = ctx.spawn({ member: `interface.${key}` });
    ctx.setTransform(e, { position: [x, y, 0], scale: [w, h, 1] });
    ctx.add(e, Canvas, { layer: 1, order });
    ctx.add(e, MeshInstance, { mesh: ctx.mesh(quad), material: material(ctx, name), layers: 2, castShadows: false, tint: color });
    pictures.set(key, { e, step: ctx.tick, now: "" });
    return;
  }
  const now = `${name}|${x}|${y}|${w}|${h}|${color.join()}`;
  if (now === p.now || p.step === ctx.tick) return;
  p.now = now;
  ctx.setTransform(p.e, { position: [x, y, 0], scale: name ? [Math.max(0.01, w), Math.max(0.01, h), 1] : [0, 0, 0] });
  if (name) ctx.set(p.e, MeshInstance, { tint: color });
}
function label(ctx, key, text, x = 0, y = 0, size = 22, o = {}) {
  let l = labels.get(key);
  if (!l) {
    if (!text) return;
    const e = ctx.spawn({ member: `interface.${key}` });
    ctx.add(e, Canvas, { layer: 2 });
    labels.set(key, l = { e, now: "" });
  }
  const now = `${text}|${x}|${y}|${size}|${o.align}|${o.color?.join()}`;
  if (now === l.now) return;
  l.now = now;
  ctx.setTransform(l.e, { position: [x, y, 0] });
  ctx.setLabel(l.e, { text: text ?? "", size, align: o.align ?? "center", baseline: "middle", color: o.color ?? PAPER, layers: 2, letterSpacing: o.spacing ?? 0, shadow: { x: 0, y: -size * 0.05, blur: size * 0.12, color: [0, 0, 0, 0.75] } });
}
export {
  DIM,
  GOLD,
  PAPER,
  RED,
  fitInterface,
  halfHeight,
  halfWidth,
  image,
  label,
  spawnInterface
};
