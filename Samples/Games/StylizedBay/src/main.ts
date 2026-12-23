import { Canvas, Lens, Light, MeshInstance, Quat, Scalar, Transform, defineSystem, type SoundHandle, type StepContext } from "@haniya/engine";
import { props } from "./assets";
import { START } from "./boat";
import { Orbit, spawnCamera } from "./camera";
import "./hud";
import { resetLanterns, spawnLanterns } from "./lanterns";
import { resources } from "./look";
import { Menu } from "./menu";
import { spawnMoving } from "./places";
import { SpriteName, spawnInterfaceCamera } from "./sprites";
import { spawnLights } from "./weather";
import { Boat, Floating, Game, Gull, Happened, LANTERNS, Lantern, Layer, Stage, game, tell, type What } from "./world";

defineSystem({
  name: "bay.build", phase: "Begin",
  writes: [Transform, MeshInstance, Canvas, Light, Lens, Game, Boat, Lantern, Floating, Gull, Orbit, Menu, SpriteName],
  run(ctx: StepContext) {
    if (ctx.tick !== 0n) return;
    const { sun, lamp, beams } = spawnLights(ctx);
    resources(ctx);
    spawnMoving(ctx, beams);
    spawnLanterns(ctx);
    const { root: boat } = ctx.spawnModel(props.boat, { member: "boat", position: START.position, rotation: Quat.fromAxisAngle([0, 1, 0], START.heading), layers: Layer.World });
    ctx.add(boat, Boat, { heading: START.heading });
    const camera = spawnCamera(ctx), state = ctx.spawn({ member: "game" });
    ctx.add(state, Game, { boat, camera, sun, lamp, beams });
    ctx.add(state, Menu);
    spawnInterfaceCamera(ctx);
  },
});

/** The course of the evening: title, sailing, the lighting of the tower, and time to look around. */
defineSystem({
  name: "bay.game", writes: [Game, Boat, Lantern, Transform, Orbit, Happened], after: ["bay.build"],
  run(ctx: StepContext) {
    const now = game(ctx);
    if (!now || now.state.paused) return;
    const { id, state } = now;
    const enter = (stage: number, more = {}) => ctx.set(id, Game, { stage, since: 0, ...more });
    ctx.set(id, Game, { since: state.since + ctx.dt, shake: Math.max(0, state.shake - ctx.dt * 1.8) });
    if (state.stage === Stage.Title && ctx.actionPressed("confirm")) {
      enter(Stage.Sailing);
      tell(ctx, "start");
    } else if (state.stage === Stage.Sailing) {
      ctx.set(id, Game, { time: state.time + ctx.dt });
      if (state.delivered === LANTERNS) {
        enter(Stage.Finale, { best: state.best ? Math.min(state.best, state.time) : state.time });
        tell(ctx, "finale");
      }
    } else if (state.stage === Stage.Finale && state.since > 11) enter(Stage.Evening);
    else if (state.stage === Stage.Evening && ctx.actionPressed("again")) {
      enter(Stage.Sailing, { delivered: 0, time: 0, wantedDay: 1 });
      resetLanterns(ctx);
      ctx.set(state.boat, Boat, { heading: START.heading, speed: 0, turn: 0, hurt: 0, effort: 0 });
      ctx.set(state.boat, Transform, { position: START.position });
      ctx.set(state.camera, Orbit, { yaw: START.heading, pitch: 0.2, idle: 0, cut: 1 });
      ctx.skipInterpolation(state.boat);
      tell(ctx, "start");
    }
  },
});

let waves: SoundHandle | undefined;
/** What is heard and felt when something happens. */
defineSystem({
  name: "bay.feedback", reads: [Happened, Boat], writes: [Game], after: ["bay.lanterns"],
  run(ctx: StepContext) {
    const now = game(ctx);
    if (!now) return;
    waves ??= ctx.playSound("sea", { loop: true, gain: 0.5, bus: "sea", fadeIn: 1.5 });
    const effort = ctx.get(now.state.boat, Boat)!.effort;
    if (ctx.tick % 6n === 0n) ctx.setBus("sea", { gain: now.state.paused ? 0.25 : Scalar.lerp(0.55, 1, Math.min(1, effort)), fade: 0.1 });
    const react: Record<What, (count: number) => void> = {
      start: () => ctx.playSound("deliver", { gain: 0.35, rate: 0.75 }),
      catch: count => ctx.playSound("catch", { gain: 0.6, rate: 2 ** ([0, 2, 4, 7, 9, 12, 14][count % 7] / 12) }),
      bump: () => { ctx.playSound("bump", { gain: 0.8 }); ctx.set(now.id, Game, { shake: 1 }); for (const pad of ctx.input.gamepads) ctx.rumble(pad.index, { low: 0.8, high: 0.4, seconds: 0.25 }); },
      lost: () => ctx.playSound("catch", { gain: 0.5, rate: 0.5 }),
      deliver: () => ctx.playSound("deliver", { gain: 0.6 }),
      light: count => ctx.playSound("catch", { gain: 0.7, rate: 1.2 + count * 0.08 }),
      finale: () => { ctx.playSound("finale", { gain: 0.9 }); for (const pad of ctx.input.gamepads) ctx.rumble(pad.index, { low: 0.2, high: 0.5, seconds: 0.8 }); },
    };
    for (const e of ctx.events(Happened)) react[e.what as What](e.count);
  },
});
