import { Canvas, CanvasTexture, defineAsset, gen, Lens, MeshInstance } from "@haniya/engine";
const GOLD = [1, 0.76, 0.4, 1], PAPER = [0.93, 0.91, 0.86, 1], DIM = [0.62, 0.62, 0.66, 1], ICE = [0.55, 0.85, 1, 1];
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
  flask: [64, 64, (c) => {
    c.fillStyle = "#fff";
    c.beginPath();
    c.roundRect(25, 6, 14, 20, 3);
    c.fill();
    c.beginPath();
    c.arc(32, 40, 18, 0, 6.3);
    c.fill();
  }],
  ember: [64, 64, (c) => {
    c.fillStyle = "#fff";
    c.beginPath();
    c.moveTo(32, 3);
    c.quadraticCurveTo(52, 28, 48, 44);
    c.quadraticCurveTo(42, 61, 32, 61);
    c.quadraticCurveTo(22, 61, 16, 44);
    c.quadraticCurveTo(14, 30, 26, 22);
    c.quadraticCurveTo(33, 14, 32, 3);
    c.fill();
  }],
  aim: [64, 64, (c) => {
    c.strokeStyle = "#fff";
    c.lineWidth = 5;
    for (let i = 0; i < 4; i++) {
      c.beginPath();
      c.arc(32, 32, 24, i * 1.571 + 0.35, i * 1.571 + 1.22);
      c.stroke();
    }
    c.fillStyle = "#fff";
    c.beginPath();
    c.arc(32, 32, 4, 0, 6.3);
    c.fill();
  }],
  /** Stones on top of each other, the sign of the game. */
  cairn: [128, 128, (c) => {
    c.fillStyle = "#fff";
    for (const [y, w, h] of [[108, 100, 26], [80, 74, 24], [55, 52, 22], [32, 34, 18]]) {
      c.beginPath();
      c.roundRect(64 - w / 2, y - h / 2, w, h, h / 2.2);
      c.fill();
    }
    c.beginPath();
    c.moveTo(64, 0);
    c.lineTo(71, 13);
    c.lineTo(64, 20);
    c.lineTo(57, 13);
    c.closePath();
    c.fill();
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
  ICE,
  PAPER,
  fitInterface,
  halfHeight,
  halfWidth,
  image,
  label,
  spawnInterface
};
