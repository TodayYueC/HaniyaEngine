// Pictures and words of the interface, each kept under a name and touched only when it changes.
import { Canvas, type EntityId, type StepContext, type Vec4Tuple } from "@haniya/engine";
import { Sprite } from "@haniya/2d-kit";

/** Half of what a window shows from top to bottom: more units in a narrow one, or the words would not fit. */
export const halfHeight = (ctx: StepContext): number => Math.max(360, (540 * ctx.input.height) / Math.max(1, ctx.input.width));

export const GOLD: Vec4Tuple = [1, 0.78, 0.36, 1], PAPER: Vec4Tuple = [0.95, 0.92, 0.86, 1], DIM: Vec4Tuple = [0.6, 0.57, 0.66, 1];
const pictures = new Map<string, { e: EntityId; step: bigint; now: string }>(), labels = new Map<string, { e: EntityId; now: string }>();

/** Shows a picture under a name; null hides it. */
export function image(ctx: StepContext, key: string, name: string | null, x = 0, y = 0, z = 0, size: readonly [number, number] = [0, 0], color: Vec4Tuple = [1, 1, 1, 1]): void {
  let p = pictures.get(key);
  if (!p) {
    if (!name) return;
    const e = ctx.spawn();
    ctx.setTransform(e, { position: [x, y, z] });
    ctx.add(e, Canvas, { layer: Math.round(z * 10) });
    ctx.add(e, Sprite, { image: name, layers: 2, size: [...size], color });
    pictures.set(key, (p = { e, step: ctx.tick, now: "" }));
    return;
  }
  const now = `${name}|${x}|${y}|${z}|${size.join()}|${color.join()}`;
  if (now === p.now || p.step === ctx.tick) return;
  p.now = now;
  ctx.setTransform(p.e, { position: [x, y, z] });
  ctx.set(p.e, Sprite, { image: name ?? "", size: [...size], color });
}
/** The same for words. */
export function label(ctx: StepContext, key: string, text: string | null, x = 0, y = 0, size = 22, options: { align?: "left" | "center" | "right"; color?: Vec4Tuple; z?: number; maxWidth?: number } = {}): void {
  let l = labels.get(key);
  if (!l) { if (!text) return; const e = ctx.spawn(); ctx.add(e, Canvas, { layer: Math.round((options.z ?? 2) * 10) }); labels.set(key, (l = { e, now: "" })); }
  const now = `${text}|${x}|${y}|${size}|${options.align}|${options.color?.join()}`;
  if (now === l.now) return;
  l.now = now;
  ctx.setTransform(l.e, { position: [x, y, options.z ?? 2] });
  ctx.setLabel(l.e, { text: text ?? "", size, align: options.align ?? "center", baseline: "middle", color: options.color ?? PAPER, layers: 2, outline: { width: Math.min(3, size / 8), color: [0.006, 0.004, 0.012, 0.9] }, ...(options.maxWidth && { maxWidth: options.maxWidth }) });
}
