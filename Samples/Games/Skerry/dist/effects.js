import { Quat } from "@haniya/engine";
const ROOM = 900, SIZE = 11;
const kinds = {
  spark: { color: [3.4, 1.9, 0.6], end: [1.8, 0.4, 0.05], alpha: -1, size: 0.06, grow: -0.6, life: 0.55, fall: 8, drag: 1.2 },
  oil: { color: [2.8, 1.5, 0.35], end: [1.8, 0.6, 0.05], alpha: -1, size: 0.09, grow: -0.4, life: 1, fall: -2.5, drag: 1.5 },
  foam: { color: [0.62, 0.68, 0.62], end: [0.4, 0.5, 0.5], alpha: 0.95, size: 0.1, grow: 0.6, life: 0.9, fall: 11, drag: 0.8 },
  chip: { color: [0.55, 0.13, 0.06], end: [0.3, 0.06, 0.03], alpha: 1, size: 0.07, grow: -0.3, life: 0.7, fall: 13, drag: 0.5 },
  mist: { color: [0.35, 0.6, 0.56], end: [0.1, 0.25, 0.26], alpha: 0.5, size: 0.15, grow: 1.6, life: 1, fall: -0.8, drag: 2.5 },
  dust: { color: [0.3, 0.32, 0.28], end: [0.2, 0.24, 0.24], alpha: 0.35, size: 0.12, grow: 2, life: 0.6, fall: -0.4, drag: 4 }
};
const table = Object.values(kinds), names = Object.keys(kinds);
const all = new Float32Array(ROOM * SIZE), drawn = new Float32Array(ROOM * 8);
let count = 0, buffer;
function burst(ctx, name, at, much, speed, up = 0.5, spread = 0.15) {
  const kind = names.indexOf(name), k = table[kind], r = () => ctx.random("effects");
  for (let i = 0; i < much && count < ROOM; i++) {
    const o = count++ * SIZE, a = r() * Math.PI * 2, y = r() * 2 - 1, flat = Math.sqrt(1 - y * y), v = speed * (0.35 + 0.65 * r()), b = r() * Math.PI * 2, s = spread * Math.sqrt(r());
    all.set([at[0] + Math.cos(b) * s, at[1] + 0.1 * r(), at[2] + Math.sin(b) * s, Math.cos(a) * flat * v, (Math.abs(y) + up * 1.6) * v, Math.sin(a) * flat * v, 0, k.life * (0.6 + 0.7 * r()), k.size * (0.6 + 0.8 * r()), kind, k.drag], o);
  }
}
function drawEffects(ctx, around, turn, dt, w) {
  for (let i = 0; i < count; i++) {
    const o = i * SIZE, k = table[all[o + 9]];
    all[o + 6] += dt;
    if (all[o + 6] >= all[o + 7]) {
      all.copyWithin(o, --count * SIZE, count * SIZE + SIZE);
      i--;
      continue;
    }
    const slow = Math.exp(-all[o + 10] * dt), t = all[o + 6] / all[o + 7];
    all[o + 3] *= slow;
    all[o + 4] = (all[o + 4] - k.fall * dt) * slow;
    all[o + 5] *= slow;
    for (let n = 0; n < 3; n++) all[o + n] += all[o + 3 + n] * dt;
    drawn.set([all[o], all[o + 1], all[o + 2], all[o + 8] * (1 + k.grow * t), ...k.color.map((c, n) => c + (k.end[n] - c) * t), k.alpha * Math.min(1, (1 - t) * 2.5)], i * 8);
  }
  buffer ??= ctx.createBuffer({ name: "sparks", size: ROOM * 32, usage: ["storage", "transferDst"] });
  if (count) ctx.updateBuffer(buffer, 0, drawn.subarray(0, count * 8));
  const four = (v, last) => [v[0], v[1], v[2], last], right = four(Quat.rotate(turn, [1, 0, 0]), 0), upward = four(Quat.rotate(turn, [0, 1, 0]), 0), over = { color: { src: "one", dst: "oneMinusSrcAlpha" } };
  ctx.setRenderPipeline({ passes: [
    ...w.rain > 0 ? [{ name: "rain", slot: "afterTransparent", shader: "rain", uniforms: { around: four(around, Number(ctx.tick) * ctx.dt), right, wind: four(w.wind, 0), colour: four(w.colour, 1) }, draw: { vertices: 6, instances: w.rain }, cull: "none", blend: over, depthWrite: false, attachSceneDepth: true }] : [],
    ...count ? [{ name: "sparks", slot: "afterTransparent", shader: "sparks", buffers: { sparks: buffer }, uniforms: { right, upward }, draw: { vertices: 6, instances: count }, cull: "none", blend: over, depthWrite: false, attachSceneDepth: true }] : [],
    { name: "press", slot: "beforePost", shader: "press", uniforms: { ink: four(w.ink, 1), wide: w.wide } }
  ] });
}
export {
  burst,
  drawEffects
};
