// What flies and falls: shards of ice, spears from above, and rings that run over the ground.
import { MeshInstance, Quat, Transform, Vec3, type EntityId, type StepContext } from "@haniya/engine";
import { physics } from "@haniya/physics-jolt";
import { burst } from "./effects";
import { hurt } from "./fighters";
import { looks } from "./looks";
import { props, type Prop } from "./props";
import { play } from "./sounds";
import { flat, game } from "./state";
import { world } from "./world";

interface Shot { e: EntityId; mark?: EntityId; born: bigint; kind: "ice" | "spear" | "ring"; at: Vec3; way: Vec3; time: number; wide: number; power: number; met: boolean }
const shots: Shot[] = [];
/** Whether a wave reaches a place within these seconds, or a spear falls there. */
export const threatens = (at: Vec3, seconds: number): boolean => shots.some((s) => { const r = 0.8 + s.time * 10, d = flat(s.at, at); return s.kind === "ring" ? !s.met && d < s.wide && d > r && d - r < 10 * seconds : s.kind === "spear" && !s.met && s.time > -seconds && d < s.wide + 0.4; });
function show(ctx: StepContext, prop: Prop, at: Vec3, scale: number | Vec3): EntityId {
  const e = ctx.spawn({ member: prop });
  ctx.setTransform(e, { position: at, scale: typeof scale === "number" ? [scale, scale, scale] : scale }); ctx.setParent(e, world!.scene.root!);
  ctx.add(e, MeshInstance, { mesh: ctx.mesh(props[prop]), material: ctx.material(looks.plain), castShadows: prop === "spear" });
  return e;
}
export function ice(ctx: StepContext, from: Vec3, to: Vec3): void {
  shots.push({ e: show(ctx, "ice", from, 1.1), born: ctx.tick, kind: "ice", at: from, way: Vec3.scale(Vec3.normalize(Vec3.sub(to, from)), 13), time: 0, wide: 0, power: 14, met: false });
}
/** A spear that hangs in the air above its shadow, and falls. */
export function spear(ctx: StepContext, at: Vec3, after: number): void {
  shots.push({ e: show(ctx, "spear", [at[0], at[1] + 11, at[2]], 1.5), mark: show(ctx, "disc", [at[0], at[1] + 0.05, at[2]], [0.01, 1, 0.01]), born: ctx.tick, kind: "spear", at, way: [0, 0, 0], time: -after, wide: 1.25, power: 24, met: false });
}
/** A wave over the ground. Those who roll through it are not hurt. */
export function ring(ctx: StepContext, at: Vec3, wide: number, power: number): void { shots.push({ e: show(ctx, "ring", at, [0.5, 2, 0.5]), born: ctx.tick, kind: "ring", at, way: [0, 0, 0], time: 0, wide, power, met: false }); }
export const noShots = (): void => { shots.length = 0; };

export function shotsStep(ctx: StepContext, dt: number): void {
  const h = world!.hero;
  for (const s of [...shots]) {
    if (ctx.tick <= s.born) continue;
    s.time += dt;
    let gone = false;
    if (s.kind === "ice") {
      const hit = dt > 0 ? physics.raycast(s.at, s.way, Vec3.length(s.way) * dt + 0.15, { layers: ["still", "prop", "default"] }) : null;
      s.at = Vec3.addScaled(s.at, s.way, dt);
      if (dt > 0) burst(ctx, "frost", s.at, 1, 0.5);
      const close = flat(s.at, h.at) < 0.55 && s.at[1] > h.at[1] - 0.1 && s.at[1] < h.at[1] + 1.8;
      if (close && hurt(ctx, h, s.power, Vec3.sub(s.at, s.way), 3) || hit || s.time > 3) { gone = true; burst(ctx, "frost", s.at, 24, 3.4); play(ctx, "shatter", s.at, 0.8); }
      ctx.set(s.e, Transform, { position: s.at, rotation: Quat.fromEuler(s.time * 9, s.time * 7, 0) });
    } else if (s.kind === "spear") {
      const high = s.time < 0 ? 11 - 0.4 * Math.sin(s.time * 9) : Math.max(0.5, 11 - 34 * s.time - 30 * s.time * s.time), grow = Math.min(1, (s.time + 1.1) / 1.0) * s.wide;
      ctx.set(s.e, Transform, { position: [s.at[0], s.at[1] + high, s.at[2]] });
      if (s.mark) ctx.set(s.mark, Transform, { scale: [Math.max(0.01, grow), 1, Math.max(0.01, grow)] });
      if (high <= 0.5 && !s.met) { s.met = true; if (flat(s.at, h.at) < s.wide + 0.2) hurt(ctx, h, s.power, s.at, 4); burst(ctx, "frost", s.at, 26, 5); burst(ctx, "snow", s.at, 8, 2.4); play(ctx, "shatter", s.at); game.shake = Math.max(game.shake, 0.25); if (s.mark) { ctx.destroy(s.mark); delete s.mark; } s.time = 0.3; }
      gone = s.met && s.time > 0.75;
    } else {
      const r = 0.8 + s.time * 10;
      ctx.set(s.e, Transform, { scale: [r, 3.5 * Math.max(0.1, 1 - r / s.wide), r] });
      if (!s.met && Math.abs(flat(s.at, h.at) - r) < 0.55 && h.at[1] - s.at[1] < 0.9) { if (h.safe) s.met = true; else s.met = hurt(ctx, h, s.power, s.at, 7); }
      for (let i = 0; i < 2 && dt > 0; i++) { const a = ctx.random("effects") * 6.283; burst(ctx, "snow", [s.at[0] + Math.cos(a) * r, s.at[1] + 0.1, s.at[2] + Math.sin(a) * r], 1, 1.2); }
      gone = r > s.wide;
    }
    if (gone) { ctx.destroy(s.e); if (s.mark) ctx.destroy(s.mark); shots.splice(shots.indexOf(s), 1); }
  }
}
