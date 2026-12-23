import { Canvas, MeshInstance, Scalar, Transform, Vec3, defineSystem, type CanvasTexture, type EntityId, type StepContext } from "@haniya/engine";
import { drawLantern } from "./signs";
import { Boat, Float, Game, Happened, LANTERNS, Lantern, Stage, each, game } from "./world";
import { DOCK } from "./terrain";
import { FADED, GOLD, HEIGHT, INK, PAPER, Sprite, SpriteName, halfWidth } from "./sprites";
import { countLanterns } from "./lanterns";
import { Orbit } from "./camera";
import { clock, words } from "./text";

const plate = (c: CanvasTexture, x: number, y: number, w: number, h: number, r: number) => {
  c.fillStyle = "rgba(43,34,51,0.28)";
  c.beginPath(); c.roundRect(x + 2, y + 4, w, h, r); c.fill();
  c.fillStyle = PAPER;
  c.beginPath(); c.roundRect(x, y, w, h, r); c.fill();
};
const type = (c: CanvasTexture, text: string, x: number, y: number, size: number, color: string, align: "left" | "center" | "right" = "center", maxWidth?: number) => {
  c.fontSize = size;
  c.textAlign = align;
  c.textBaseline = "middle";
  c.fillStyle = color;
  c.fillText(text, x, y, maxWidth ? { maxWidth } : {});
};

const counter = new Sprite("counter", 372, 76, 1, (c, state) => {
  const [home, following] = state.split(",").map(Number);
  plate(c, 4, 4, 362, 64, 32);
  for (let i = 0; i < LANTERNS; i++) {
    const x = 40 + i * 48;
    if (i < home) drawLantern(c, x, 36, 0.6);
    else {
      c.globalAlpha = i < home + following ? 1 : 0.32;
      c.strokeStyle = i < home + following ? GOLD : INK;
      c.lineWidth = 3;
      c.beginPath(); c.roundRect(x - 11, 24, 22, 27, 6); c.moveTo(x - 14, 23); c.lineTo(x - 5, 13); c.lineTo(x + 5, 13); c.lineTo(x + 14, 23); c.closePath(); c.stroke();
      if (i < home + following) { c.fillStyle = "rgba(255,190,80,0.55)"; c.fill(); }
      c.globalAlpha = 1;
    }
  }
});
const timer = new Sprite("timer", 150, 60, 1, (c, state) => { plate(c, 4, 4, 140, 48, 24); type(c, state, 74, 29, 25, INK); });
const task = new Sprite("task", 640, 64, 1, (c, state) => {
  c.fontSize = 23;
  const w = c.measureText(state).width + 64;
  plate(c, 320 - w / 2, 6, w, 48, 24);
  type(c, state, 320, 31, 23, INK);
}, 2);
const arrow = new Sprite("arrow", 56, 56, 2, (c, state) => {
  c.fillStyle = state === "dock" ? "#d9603f" : GOLD;
  c.strokeStyle = "#fff4de";
  c.lineWidth = 4;
  c.lineJoin = "round";
  c.beginPath(); c.moveTo(28, 5); c.lineTo(48, 47); c.lineTo(28, 37); c.lineTo(8, 47); c.closePath(); c.fill(); c.stroke();
});
const distance = new Sprite("distance", 110, 34, 2, (c, state) => {
  c.fontSize = 21;
  c.lineWidth = 5;
  c.lineJoin = "round";
  c.textAlign = "center";
  c.textBaseline = "middle";
  c.strokeStyle = "rgba(43,34,51,0.75)";
  c.strokeText(state, 55, 17);
  c.fillStyle = "#fff4de";
  c.fillText(state, 55, 17);
});
const title = new Sprite("title", 1000, 170, 1, (c, state) => {
  const [name, story] = state.split("|");
  c.fontSize = 78;
  c.textAlign = "center";
  c.textBaseline = "middle";
  c.lineJoin = "round";
  c.lineWidth = 13;
  c.strokeStyle = "rgba(60,34,60,0.80)";
  const half = c.measureText(name).width / 2;
  c.strokeText(name, 500, 60);
  c.fillStyle = c.createLinearGradient(0, 22, 0, 100).addColorStop(0, "#fff7e3").addColorStop(1, "#ffc873");
  c.fillText(name, 500, 60);
  for (const side of [-1, 1]) drawLantern(c, 500 + side * (half + 62), 62, 0.75);
  c.lineWidth = 6;
  c.fontSize = 21;
  c.strokeText(story, 500, 134);
  c.fillStyle = "#fff4de";
  c.fillText(story, 500, 134);
});
const start = new Sprite("start", 420, 64, 1, (c, state) => {
  c.fontSize = 21;
  const w = c.measureText(state).width + 72;
  plate(c, 210 - w / 2, 6, w, 48, 24);
  type(c, state, 210, 31, 21, INK);
});
const hint = new Sprite("hint", 1000, 34, 1, (c, state) => {
  c.fontSize = 17;
  c.lineWidth = 4;
  c.lineJoin = "round";
  c.textAlign = "center";
  c.textBaseline = "middle";
  c.strokeStyle = "rgba(43,34,51,0.65)";
  c.strokeText(state, 500, 17);
  c.fillStyle = "#fff4de";
  c.fillText(state, 500, 17);
});
const result = new Sprite("result", 620, 250, 3, (c, state) => {
  const [name, time, best, again] = state.split("|");
  plate(c, 8, 8, 600, 228, 34);
  type(c, name, 308, 66, 46, "#b8492f");
  type(c, time, 308, 126, 30, INK);
  type(c, best, 308, 162, 21, FADED);
  type(c, again, 308, 204, 20, INK, "center", 560);
});

/** The nearest thing worth sailing to. */
function goal(ctx: StepContext, from: Vec3): { at: Vec3; dock: boolean } | undefined {
  const { following, drifting } = countLanterns(ctx);
  let best: Vec3 | undefined;
  each(ctx, Lantern, (id: EntityId) => {
    if (ctx.get(id, Lantern)!.state !== Float.Drifting) return;
    const at = ctx.get(id, Transform)!.position;
    if (!best || Vec3.distance(at, from) < Vec3.distance(best, from)) best = at;
  });
  if (following && (!drifting || !best || Vec3.distance(DOCK, from) < Vec3.distance(best, from) || following >= 3)) return { at: DOCK, dock: true };
  return best && { at: best, dock: false };
}

let lostUntil = 0;
defineSystem({
  name: "bay.interface", reads: [Game, Boat, Orbit, Lantern, Happened, Transform], writes: [Transform, MeshInstance, Canvas, SpriteName], after: ["bay.weather"],
  run(ctx: StepContext) {
    const now = game(ctx);
    if (!now) return;
    const { state } = now, say = words(ctx), right = halfWidth(ctx), top = HEIGHT / 2, time = Number(ctx.tick) * ctx.dt, sailing = state.stage === Stage.Sailing && !state.paused;
    const { following, flying, drifting } = countLanterns(ctx), hull = ctx.get(state.boat, Transform)!.position;
    if (ctx.events(Happened).some(e => e.what === "lost")) lostUntil = time + 3;
    else if (lostUntil > time + 3) lostUntil = 0;

    const waiting = state.stage === Stage.Title && !state.paused;
    title.show(ctx, waiting ? `${say.title}|${say.subtitle}` : null, [0, top - 108, 0]);
    start.show(ctx, waiting ? say.start : null, [0, -top + 82, 0], { scale: 1 + 0.02 * Math.sin(time * 3) });
    hint.show(ctx, !state.paused && (state.stage === Stage.Title || (state.stage === Stage.Sailing && state.since < 9)) ? say.hint : null, [0, -top + 30, 0]);
    counter.show(ctx, sailing ? `${state.delivered},${following + flying}` : null, [-right + 204, top - 52, 0]);
    timer.show(ctx, sailing ? clock(state.time) : null, [right - 96, top - 48, 0]);
    task.show(ctx, !sailing ? null : time < lostUntil ? say.lost : following ? say.bring : state.since > 9 && state.since < 16 ? say.avoid : drifting ? say.find : null, [0, top - 142, 0]);

    const to = sailing ? goal(ctx, hull) : undefined;
    if (to) {
      const view = ctx.get(state.camera, Orbit)!, away = Vec3.sub(to.at, hull), far = Math.hypot(away[0], away[2]);
      // Turned with the camera, so that up is straight ahead.
      const angle = Math.atan2(-away[0], -away[2]) - Math.atan2(view.eye[0] - view.aim[0], view.eye[2] - view.aim[2]);
      arrow.show(ctx, to.dock ? "dock" : "lantern", [0, top - 52, 0], { angle, scale: 1 + 0.06 * Math.sin(time * 5) });
      distance.show(ctx, `${Math.round(far)} m`, [0, top - 98, 0]);
    } else { arrow.show(ctx, null); distance.show(ctx, null); }

    const done = state.stage === Stage.Evening && !state.paused && state.since < 14 || state.stage === Stage.Finale && state.since > 5;
    result.show(ctx, done ? `${say.finale}|${say.result}  ${clock(state.time)}|${say.best}  ${clock(state.best)}|${say.again}` : null, [0, -top + 160, 0], { scale: Scalar.smoothstep(0, 0.4, state.stage === Stage.Finale ? state.since - 5 : 1) });
  },
});
