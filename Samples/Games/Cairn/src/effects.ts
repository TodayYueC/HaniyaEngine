// What flies about: sparks, dust, embers and splinters of light, moved here and drawn at once; and what the weather brings.
import { Quat, Vec3, type BufferHandle, type ReadonlyVec3, type StepContext } from "@haniya/engine";
import type { Rgb } from "./shapes";

const ROOM = 1600, SIZE = 11;  // x y z, vx vy vz, age, life, size, kind, drag
interface Kind { color: Rgb; end: Rgb; /** Below 0: light. */ alpha: number; size: number; grow: number; life: number; fall: number; drag: number }
const kinds = {
  spark: { color: [4, 2.4, 0.9], end: [2, 0.4, 0.05], alpha: -1, size: 0.05, grow: -0.6, life: 0.5, fall: 9, drag: 1.5 },
  frost: { color: [1.2, 2.8, 4], end: [0.1, 0.5, 1.4], alpha: -1, size: 0.055, grow: -0.6, life: 0.7, fall: 6, drag: 1.5 },
  ember: { color: [4.5, 1.7, 0.35], end: [1.4, 0.15, 0.02], alpha: -1, size: 0.035, grow: -0.7, life: 1.8, fall: -0.9, drag: 0.6 },
  flame: { color: [3.2, 1.25, 0.28], end: [1.6, 0.12, 0.01], alpha: -0.4, size: 0.11, grow: -0.75, life: 0.5, fall: -3.4, drag: 2 },
  soul: { color: [3.4, 2.2, 0.8], end: [2, 0.7, 0.1], alpha: -1, size: 0.07, grow: -0.3, life: 1.2, fall: -2.2, drag: 1.8 },
  dust: { color: [0.42, 0.36, 0.28], end: [0.42, 0.36, 0.3], alpha: 0.2, size: 0.16, grow: 2.6, life: 0.9, fall: -0.3, drag: 3.5 },
  snow: { color: [0.75, 0.82, 0.95], end: [0.7, 0.78, 0.95], alpha: 0.4, size: 0.17, grow: 2.4, life: 0.9, fall: 0.3, drag: 3 },
  heal: { color: [1.6, 3.2, 1], end: [0.4, 1.4, 0.2], alpha: -1, size: 0.05, grow: -0.4, life: 1.1, fall: -1.6, drag: 1 },
} satisfies Record<string, Kind>;
export type SparkName = keyof typeof kinds;
const table = Object.values(kinds), names = Object.keys(kinds) as SparkName[];

const all = new Float32Array(ROOM * SIZE), drawn = new Float32Array(ROOM * 8);
let count = 0, buffer: BufferHandle | undefined;
export const weather = { kind: 0, wind: [0, 0, 0] as Vec3, amount: 0 };

/** Throws `much` of something from a place: `way` is where to, `wide` how far apart. */
export function burst(ctx: StepContext, name: SparkName, at: ReadonlyVec3, much: number, speed: number, way: ReadonlyVec3 = [0, 0.4, 0], spread = 0.1, big = 1): void {
  const kind = names.indexOf(name), r = () => ctx.random("effects");
  for (let i = 0; i < much && count < ROOM; i++) {
    const o = count++ * SIZE, a = r() * Math.PI * 2, y = r() * 2 - 1, flat = Math.sqrt(1 - y * y), v = speed * (0.35 + 0.65 * r()), b = r() * Math.PI * 2, s = spread * Math.sqrt(r());
    all.set([at[0] + Math.cos(b) * s, at[1] + (r() - 0.5) * spread, at[2] + Math.sin(b) * s, (Math.cos(a) * flat + way[0] * 1.6) * v, (y + way[1] * 1.6) * v, (Math.sin(a) * flat + way[2] * 1.6) * v, 0, table[kind]!.life * (0.6 + 0.7 * r()) * Math.sqrt(big), table[kind]!.size * (0.6 + 0.8 * r()) * big, kind, table[kind]!.drag], o);
  }
}
export function forget(): void { count = 0; }
/** Moves everything and hands it to the picture. */
export function drawEffects(ctx: StepContext, eye: Vec3, turn: Quat, dt: number, detail: number): void {
  for (let i = 0; i < count; i++) {
    const o = i * SIZE, k = table[all[o + 9]!]!;
    all[o + 6]! += dt;
    if (all[o + 6]! >= all[o + 7]!) { all.copyWithin(o, --count * SIZE, count * SIZE + SIZE); i--; continue; }
    const slow = Math.exp(-all[o + 10]! * dt);
    all[o + 3]! *= slow; all[o + 4] = (all[o + 4]! - k.fall * dt) * slow; all[o + 5]! *= slow;
    for (let n = 0; n < 3; n++) all[o + n]! += all[o + 3 + n]! * dt;
    const t = all[o + 6]! / all[o + 7]!, fade = Math.min(1, (1 - t) * 2.5);
    drawn.set([all[o]!, all[o + 1]!, all[o + 2]!, all[o + 8]! * (1 + k.grow * t), k.color[0] + (k.end[0] - k.color[0]) * t, k.color[1] + (k.end[1] - k.color[1]) * t, k.color[2] + (k.end[2] - k.color[2]) * t, k.alpha * fade], i * 8);
  }
  buffer ??= ctx.createBuffer({ name: "sparks", size: ROOM * 32, usage: ["storage", "transferDst"] });
  if (count) ctx.updateBuffer(buffer, 0, drawn.subarray(0, count * 8));
  const right = [...Quat.rotate(turn, [1, 0, 0]), 0] as [number, number, number, number], upward = [...Quat.rotate(turn, [0, 1, 0]), 0] as [number, number, number, number], over = { color: { src: "one", dst: "oneMinusSrcAlpha" } } as const;
  const flakes = Math.round(weather.amount * detail);
  ctx.setRenderPipeline({ passes: [
    ...(flakes > 0 ? [{ name: "weather", slot: "afterTransparent" as const, shader: "weather", uniforms: { kind: weather.kind, eye: [...eye, Number(ctx.tick) * ctx.dt] as [number, number, number, number], right, upward, wind: [...weather.wind, 0] as [number, number, number, number], amount: 1 }, draw: { vertices: 6, instances: flakes }, cull: "none" as const, blend: over, depthWrite: false, attachSceneDepth: true }] : []),
    ...(count ? [{ name: "sparks", slot: "afterTransparent" as const, shader: "sparks", buffers: { sparks: buffer }, uniforms: { right, upward }, draw: { vertices: 6, instances: count }, cull: "none" as const, blend: over, depthWrite: false, attachSceneDepth: true }] : []),
  ] });
}
