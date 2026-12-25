/** A camera that follows, and things that stand in front of each other by where their feet are. */
import { defineSystem, Lens, Transform, type EntityId } from "@haniya/engine";
import { Camera2D, Ordered } from "./components";

defineSystem({
  name: "kit2d.order", phase: "PostGame", reads: [Ordered], writes: [Transform], after: ["kit2d.tiles"],
  run(ctx) {
    ctx.query([Ordered, Transform], (q) => {
      const at = q.Transform.position, o = q.Ordered;
      for (let i = 0; i < q.count; ++i) at[i * 3 + 2] = o.z[i]! - (at[i * 3 + 1]! + o.foot[i]!) * o.scale[i]!;
    });
  },
});

const limit = (at: number, low: number, high: number, half: number): number => (high - low <= 2 * half ? (low + high) / 2 : Math.min(Math.max(at, low + half), high - half));
defineSystem({
  name: "kit2d.follow", phase: "PostGame", reads: [], writes: [Camera2D, Lens, Transform], after: ["kit2d.order"],
  run(ctx) {
    const all: EntityId[] = [];
    ctx.query([Camera2D, Lens, Transform], (q) => { for (const e of q.entities) all.push(e as EntityId); });
    for (const e of all) {
      const c = ctx.get(e, Camera2D)!, lens = ctx.get(e, Lens)!, t = ctx.get(e, Transform)!;
      let { height } = lens;
      if (c.zoom > 0 && ctx.input.height > 0) {
        height = (ctx.input.height * lens.viewport[3]) / (c.zoom * c.pixels);
        if (height !== lens.height) ctx.set(e, Lens, { height });
      }
      // Without the shaking of the step before.
      let [x, y] = t.position;
      const was = shaken.get(e);
      if (was) x -= was[0], y -= was[1];
      if (c.follow && ctx.alive(c.follow)) {
        const m = ctx.worldMatrix(c.follow), tx = m[12] + c.offset[0], ty = m[13] + c.offset[1];
        const beyond = (from: number, to: number, room: number) => to - Math.min(Math.max(to - from, -room / 2), room / 2);
        const gx = beyond(x, tx, c.dead[0]), gy = beyond(y, ty, c.dead[1]), part = c.smooth > 0 ? 1 - Math.exp(-c.smooth * ctx.dt) : 1;
        x += (gx - x) * part, y += (gy - y) * part;
      }
      const [left, bottom, right, top] = c.limits;
      if (right > left && ctx.input.height > 0) x = limit(x, left, right, ((height / 2) * ctx.input.width * lens.viewport[2]) / (ctx.input.height * lens.viewport[3]));
      if (top > bottom) y = limit(y, bottom, top, height / 2);
      if (c.shake > 0) {
        const now = Number(ctx.tick) * ctx.dt, by: [number, number] = [c.shake * Math.sin(now * 61) * Math.cos(now * 17), c.shake * Math.sin(now * 53 + 2) * Math.cos(now * 23)], left2 = c.shake * Math.exp(-6 * ctx.dt);
        shaken.set(e, by), (x += by[0]), (y += by[1]), ctx.set(e, Camera2D, { shake: left2 < 1e-3 ? 0 : left2 });
      } else shaken.delete(e);
      if (x !== t.position[0] || y !== t.position[1]) ctx.setTransform(e, { position: [x, y, t.position[2]] });
    }
  },
});
const shaken = new Map<EntityId, [number, number]>();
/** @internal */
export const shaking = {
  keep: (keep: (e: EntityId) => unknown) => Array.from(shaken, ([e, by]) => [keep(e), by]),
  find(kept: [never, [number, number]][], find: (e: never) => EntityId | null): void { shaken.clear(); for (const [who, by] of kept) { const e = find(who); if (e !== null) shaken.set(e, by); } },
};
