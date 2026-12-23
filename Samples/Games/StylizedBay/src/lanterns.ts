import { Quat, Scalar, Transform, Vec3, defineSystem, type EntityId, type StepContext } from "@haniya/engine";
import { LAMP_HEIGHT } from "./buildings";
import { props } from "./assets";
import { DOCK, LIGHTHOUSE } from "./terrain";
import { Boat, Float, Game, Happened, LANTERNS, Lantern, Layer, Stage, each, game, tell } from "./world";
import { sea } from "./waves";

/** Where the storm left them. */
export const ADRIFT: readonly (readonly [number, number])[] = [[13, 3], [-17.5, 13], [-33, 5], [2, 32], [29, 25], [-26, 38], [-48, 9]];
export const REACH = 2.3, DOCK_REACH = 5.2;
const LAMP: Vec3 = [LIGHTHOUSE[0], LIGHTHOUSE[1] + LAMP_HEIGHT, LIGHTHOUSE[2]];

export function spawnLanterns(ctx: StepContext): void {
  ADRIFT.forEach(([x, z], index) => {
    const { root } = ctx.spawnModel(props.lantern, { member: `lantern${index}`, position: [x, 0, z], layers: Layer.World });
    ctx.add(root, Lantern, { index });
  });
}
export function resetLanterns(ctx: StepContext): void {
  each(ctx, Lantern, id => {
    const { index } = ctx.get(id, Lantern)!, [x, z] = ADRIFT[index];
    ctx.set(id, Lantern, { state: Float.Drifting, order: 0, time: 0 });
    ctx.set(id, Transform, { position: [x, 0, z], scale: [1, 1, 1] });
    ctx.skipInterpolation(id);
  });
}
export function countLanterns(ctx: StepContext) {
  const count = { drifting: 0, following: 0, flying: 0, home: 0 };
  each(ctx, Lantern, id => { count[(["drifting", "following", "flying", "home"] as const)[ctx.get(id, Lantern)!.state]]++; });
  return count;
}

defineSystem({
  name: "bay.lanterns", reads: [Boat], writes: [Lantern, Transform, Game, Happened], after: ["bay.boat"],
  run(ctx: StepContext) {
    const now = game(ctx);
    if (!now || now.state.paused) return;
    const { state } = now, time = Number(ctx.tick) * ctx.dt, boat = ctx.get(state.boat, Boat)!, hull = ctx.get(state.boat, Transform)!.position;
    const all: { id: EntityId; lantern: { index: number; state: number; order: number; time: number; from: Vec3 }; at: Vec3 }[] = [];
    each(ctx, Lantern, id => all.push({ id, lantern: ctx.get(id, Lantern)!, at: ctx.get(id, Transform)!.position }));
    const chain = all.filter(l => l.lantern.state === Float.Following).sort((a, b) => a.lantern.order - b.lantern.order);
    const bumped = ctx.events(Happened).find(e => e.what === "bump"), playing = state.stage === Stage.Sailing;

    if (bumped && chain.length) {
      // The last one comes loose and drifts where it is.
      const lost = chain.pop()!;
      Object.assign(lost.lantern, { state: Float.Drifting, time: -2.5 });
      tell(ctx, "lost", lost.at, chain.length);
    }
    if (playing && chain.length && Vec3.distance([hull[0], 0, hull[2]], DOCK) < DOCK_REACH) {
      chain.forEach((l, i) => Object.assign(l.lantern, { state: Float.Flying, time: -0.35 * i, from: l.at }));
      tell(ctx, "deliver", DOCK, chain.length);
      chain.length = 0;
    }
    let ahead: Vec3 = [hull[0] + Math.sin(boat.heading) * 2.6, 0, hull[2] + Math.cos(boat.heading) * 2.6];
    for (const { id, lantern, at } of all) {
      lantern.time += ctx.dt;
      if (lantern.state === Float.Drifting && playing && lantern.time > 0 && Math.hypot(at[0] - hull[0], at[2] - hull[2]) < REACH + 0.5 * boat.effort) {
        Object.assign(lantern, { state: Float.Following, order: chain.length ? chain[chain.length - 1].lantern.order + 1 : 1, time: 0 });
        chain.push({ id, lantern, at });
        tell(ctx, "catch", at, chain.length);
      }
    }
    for (const { lantern, at } of chain) {
      // A rope: closer than its length nothing pulls.
      const gap = [at[0] - ahead[0], 0, at[2] - ahead[2]] as Vec3, far = Vec3.length(gap), rope = 1.5;
      if (far > rope) {
        const wanted = Vec3.addScaled(ahead, gap, rope / far), ease = 1 - Math.exp(-9 * ctx.dt);
        at[0] += (wanted[0] - at[0]) * ease;
        at[2] += (wanted[2] - at[2]) * ease;
      }
      lantern.from = [...at];
      ahead = at;
    }
    let arrived = 0;
    for (const { id, lantern, at } of all) {
      let scale = lantern.state === Float.Home ? 0 : 1, y = 0, turn = time * 0.4 + lantern.index;
      if (lantern.state === Float.Flying) {
        const t = Scalar.clamp(lantern.time / 2.6, 0, 1), ease = t * t * (3 - 2 * t), swirl = (1 - ease) * 1.6 * Math.sin(ease * Math.PI);
        const p = Vec3.lerp(lantern.from, LAMP, ease);
        at[0] = p[0] + Math.cos(t * 11) * swirl;
        at[2] = p[2] + Math.sin(t * 11) * swirl;
        y = p[1] + Math.sin(ease * Math.PI) * 4;
        scale = 1 - 0.75 * ease;
        turn += t * 9;
        if (t >= 1) { lantern.state = Float.Home; scale = 0; arrived++; }
      } else if (scale) y = sea(at[0], at[2], time).y + 0.02;
      const bob = lantern.state === Float.Flying || !scale ? [0, 0, 0, 1] as const : Quat.fromTo([0, 1, 0], sea(at[0], at[2], time).normal);
      ctx.set(id, Transform, { position: [at[0], y, at[2]], rotation: Quat.multiply(bob, Quat.fromAxisAngle([0, 1, 0], turn)), scale: [scale, scale, scale] });
      ctx.set(id, Lantern, lantern);
    }
    if (arrived) {
      const delivered = state.delivered + arrived;
      ctx.set(now.id, Game, { delivered, wantedDay: 1 - delivered / LANTERNS });
      tell(ctx, "light", LAMP, delivered);
    }
  },
});
