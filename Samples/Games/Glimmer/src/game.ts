// The way of the game: title, caves, falling and going on, the end.
import { defineSystem, Lens, NULL_ENTITY, Transform, type EntityId, type StepContext } from "@haniya/engine";
import { Camera2D, Light2D, lights, Sprite } from "@haniya/2d-kit";
import { halfHeight } from "./draw";
import { arrive, hero, revive, shine, vanish } from "./hero";
import { levels } from "./levels";
import { files, newJourney, progress, save } from "./save";
import { music } from "./sounds";
import { game } from "./state";
import { all, enter, remove, settle, world } from "./world";

export let eye: EntityId;
let face: EntityId, playing = "", song: ReturnType<StepContext["playSound"]> | undefined;

function cave(ctx: StepContext, n: number): void {
  vanish(); enter(ctx, n); arrive(ctx);
  ctx.set(eye, Camera2D, { limits: [0, 0, levels[n]!.width, levels[n]!.height], shake: 0 });
}
export function start(ctx: StepContext, fresh: boolean): void {
  if (fresh || !progress.journey || progress.journey.done) progress.journey = newJourney();
  save();
  cave(ctx, progress.journey.level);
  game.go("playing"); game.say(world!.number === 2 ? "deep" : "lanterns"); game.paused = false; game.dark = 1;
}
/** A cave to look at behind the title and the end, without anybody in it. */
function view(ctx: StepContext, n: number, x: number, y: number, lit: boolean): void {
  vanish(); enter(ctx, n);
  ctx.set(eye, Camera2D, { follow: NULL_ENTITY, limits: [0, 0, levels[n]!.width, levels[n]!.height], shake: 0 });
  ctx.setTransform(eye, { position: [x, y, 20] });
  world!.shown = lit ? "lit" : "dark";
}
export function toTitle(ctx: StepContext): void {
  if (progress.journey) save();
  game.go("title"); game.paused = false; game.said = ""; game.dark = 1;
  view(ctx, 0, 14, 7, false);
}

function song_(ctx: StepContext): void {
  const wanted = game.stage === "title" || game.stage === "end" ? "moss" : world!.level.place;
  if (wanted === playing) return;
  if (song) ctx.stopSound(song, { fadeOut: 1.5 });
  song = ctx.playSound(music[wanted], { bus: "music", loop: true, fadeIn: 2, priority: 10 });
  playing = wanted;
}

defineSystem({
  name: "glimmer.game", phase: "PreGame", reads: [Transform], writes: [Camera2D, Lens, Sprite, Light2D],
  run(ctx: StepContext) {
    files(ctx);
    if (ctx.tick === 0n) {
      eye = ctx.spawn(); ctx.setTransform(eye, { position: [10, 7, 20] });
      ctx.add(eye, Lens, { orthographic: true, height: 11.25, layers: 1 }); ctx.add(eye, Camera2D, { zoom: 4, smooth: 7, dead: [0.6, 1.2], offset: [0, 0.8] });
      face = ctx.spawn(); ctx.setTransform(face, { position: [0, 0, 10] }); ctx.add(face, Lens, { orthographic: true, height: 720, layers: 2, order: 1 });
      return;
    }
    if (!progress.ready) return;
    if (!world) toTitle(ctx);
    song_(ctx);
    game.since += ctx.dt; game.saying -= ctx.dt;
    const zoom = Math.max(1, Math.round(ctx.input.height / 180));
    ctx.set(face, Lens, { height: halfHeight(ctx) * 2 });
    ctx.set(eye, Camera2D, { zoom, shake: world!.shake, ...(hero && hero.since > 0.03 && { follow: game.stage === "won" ? all("great")[0]!.e : hero.e }) });
    if (!world || !hero) {
      if (settle(ctx)) game.dark = Math.max(0, game.dark - ctx.dt * 1.4);
      if (world!.shown === "lit" && game.since > 0.05) {
        for (const b of all("boss")) remove(ctx, b);
        for (const l of all("lantern")) if (!l.on) shine(ctx, l, "lantern-on");
        for (const g of all("great")) if (!g.on) shine(ctx, g, "great-on");
        lights.ambient([0.42, 0.36, 0.42]);
      }
      return;
    }
    const there = settle(ctx), closing = game.stage === "lost" ? game.since > 0.9 : game.stage === "through" ? true : game.stage === "won" ? game.since > 9 : false;
    game.dark = Math.max(0, Math.min(1, game.dark + (closing || !there ? 1.6 : -1.6) * ctx.dt));
    if (game.stage === "playing" && !game.paused) progress.journey!.seconds += ctx.dt;
    if (game.stage === "won") {
      const t = Math.min(1, game.since / 5), from = world.level.ambient;
      lights.ambient([from[0] + (1 - from[0]) * t, from[1] + (0.92 - from[1]) * t, from[2] + (0.8 - from[2]) * t]);
    }
    if (game.dark < 1 || !closing) return;
    if (game.stage === "lost") { revive(hero.back, true); game.go("playing"); save(); }
    else if (game.stage === "through") { progress.journey!.level = world.number + 1; save(); cave(ctx, world.number + 1); game.go("playing"); game.say(world!.number === 2 ? "deep" : "lanterns"); }
    else if (game.stage === "won") { progress.journey!.done = true; save(); game.go("end"); view(ctx, 2, 51, 8.6, true); }
  },
});
