// Over the game: hearts, crystals, what a sign says, title and end, and the dark between the caves.
import { defineSystem, type StepContext } from "@haniya/engine";
import { DIM, GOLD, halfHeight, image, label, PAPER } from "./draw";
import { Sprite } from "@haniya/2d-kit";
import { game } from "./state";
import { hero } from "./hero";
import { levels } from "./levels";
import { menu } from "./menu";
import { progress } from "./save";
import { words } from "./text";
import { all, near, world } from "./world";

const clock = (s: number) => `${Math.floor(s / 60)}:${String(Math.floor(s % 60)).padStart(2, "0")}`;
/** Crystals in all caves. */
export const CRYSTALS = levels.reduce((sum, l) => sum + l.things.filter((t) => t.kind === "crystal").length, 0);

defineSystem({
  name: "glimmer.hud", phase: "PreGame", after: ["glimmer.foes", "glimmer.menu"], writes: [Sprite],
  run(ctx: StepContext) {
    if (!progress.ready || !ctx.input.height) return;
    const say = words(ctx), tall = halfHeight(ctx), half = (tall * ctx.input.width) / ctx.input.height, j = progress.journey, playing = world !== null && hero !== null && game.stage !== "won";
    image(ctx, "dark", game.dark > 0 ? "white" : null, 0, 0, 3, [half * 2 + 20, tall * 2 + 20], [0.008, 0.006, 0.014, Math.round(game.dark * 60) / 60]);

    for (let i = 0; i < 3; i++) image(ctx, `heart${i}`, playing ? "heart" : null, -half + 44 + i * 50, 322, 1, [0, 0], i < (hero?.health ?? 0) ? [1, 1, 1, 1] : [0.12, 0.1, 0.16, 0.8]);
    const boss = playing ? all("boss").find((b) => b.state !== "" && b.state !== "asleep") : undefined;
    const lamps = playing ? all("lantern").filter((l) => !boss || l.x > boss.home.x - 12) : [];
    image(ctx, "crystal", playing ? "sign.crystal" : null, half - 120, 322, 1);
    label(ctx, "crystals", playing ? `${j?.crystals.length ?? 0} / ${CRYSTALS}` : null, half - 94, 322, 24, { align: "left" });
    image(ctx, "lantern", playing && lamps.length ? "sign.lantern" : null, half - 250, 318, 1, [32, 64]);
    label(ctx, "lanterns", playing && lamps.length ? `${lamps.filter((l) => l.on).length} / ${lamps.length}` : null, half - 226, 322, 24, { align: "left" });

    image(ctx, "life.back", boss ? "white" : null, 0, 318, 1, [330, 18], [0.05, 0.03, 0.08, 0.85]);
    image(ctx, "life", boss ? "white" : null, -160 + (boss ? boss.health * 320 / 6 : 0), 318, 1.2, [boss ? Math.max(1, (boss.health / 3) * 320) : 1, 10], [0.85, 0.12, 0.35, 1]);

    const sign = playing && !game.paused ? all("sign").find((s) => near(s, hero!, 1.6, 1.5)) : undefined, hint = sign ? say.signs[sign.home.text ?? 0]! : null;
    const width = hint ? Math.min(820, ctx.measureText(hint, { size: 24 }).width + 70) : 0;
    image(ctx, "panel", hint ? "panel" : null, 0, -290, 1, [Math.round(width), 64]);
    label(ctx, "hint", hint, 0, -290, 24);

    const name = playing && !game.paused && world!.seconds > 0 && world!.seconds < 4 && !boss ? say.places[world!.number]! : null;
    label(ctx, "place", name, 0, 150, 52, { color: GOLD });
    const told = playing && !game.paused && game.saying > 0 && game.said ? say[game.said] : null;
    label(ctx, "told", told, 0, name ? 98 : 240, 26);

    const title = game.stage === "title", end = game.stage === "end";
    label(ctx, "title", title && !menu.deep ? "G L I M M E R" : end ? say.end : null, 0, end ? -60 : 190, end ? 48 : 78, { color: GOLD });
    label(ctx, "subtitle", title && !menu.deep ? (menu.sure ? say.sure : say.subtitle) : end && j ? say.stats(clock(j.seconds), j.crystals.length, CRYSTALS, j.falls) : null, 0, end ? -140 : 118, 24, { color: end ? PAPER : DIM });
    label(ctx, "keys", title ? say.keys : end ? `${say.thanks}    ${say.again}` : null, 0, end ? -230 : -320, end ? 22 : 19, { color: DIM });
  },
});
