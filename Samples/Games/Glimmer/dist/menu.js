import { defineSystem } from "@haniya/engine";
import { Camera2D, Sprite } from "./packages/@haniya/2d-kit/index.js";
import { start, toTitle } from "./game";
import { GOLD, image, label, PAPER } from "./draw";
import { applySettings, progress, save } from "./save";
import { play } from "./sounds";
import { game } from "./state";
import { words } from "./text";
const menu = {
  row: 0,
  /** The settings. */
  deep: false,
  /** Asked whether the old journey may go. */
  sure: false,
  wait: false
};
function rows(ctx) {
  const say = words(ctx), s = progress.settings;
  const changed = () => {
    applySettings(ctx);
    save();
  };
  const level = (key) => ({ text: say[key], value: `${"\u25CF".repeat(Math.round(s[key] * 10))}${"\u25CB".repeat(10 - Math.round(s[key] * 10))}`, turn(by) {
    s[key] = Math.max(0, Math.min(1, Math.round(s[key] * 10 + by) / 10));
    changed();
  } });
  if (menu.deep) return [
    { text: say.language, value: say.name, turn() {
      s.language = say.name === "\u4E2D\u6587" ? "en" : "zh";
      changed();
    } },
    level("music"),
    level("effects"),
    { text: say.screen, value: s.fullscreen ? say.on : say.off, turn() {
      s.fullscreen = !s.fullscreen;
      changed();
    } },
    { text: say.back, go() {
      menu.deep = false;
      menu.row = 0;
    } }
  ];
  if (menu.sure) return [{ text: say.no, go() {
    menu.sure = false;
    menu.row = 0;
  } }, { text: say.yes, go() {
    menu.sure = false;
    start(ctx, true);
  } }];
  const settings = { text: say.settings, go() {
    menu.deep = true;
    menu.row = 0;
  } };
  if (game.stage === "title") {
    const goes = progress.journey && !progress.journey.done && (progress.journey.level > 0 || progress.journey.seconds > 1);
    return [...goes ? [{ text: say.go, go() {
      start(ctx, false);
    } }] : [], { text: say.fresh, go() {
      if (goes) {
        menu.sure = true;
        menu.row = 0;
      } else start(ctx, true);
    } }, settings, { text: say.quit, go() {
      ctx.quit();
    } }];
  }
  return [{ text: say.resume, go() {
    game.paused = false;
  } }, settings, { text: say.title, go() {
    toTitle(ctx);
    menu.row = 0;
  } }];
}
defineSystem({
  name: "glimmer.menu",
  phase: "PreGame",
  after: ["glimmer.foes"],
  writes: [Sprite, Camera2D],
  run(ctx) {
    if (!progress.ready) return;
    if (game.stage === "end") {
      if (game.since > 1 && ctx.actionPressed("confirm")) {
        toTitle(ctx);
        menu.row = 0;
        menu.wait = true;
      }
    } else if (game.stage === "playing" && !game.paused && ctx.actionPressed("menu") && game.dark === 0) {
      game.paused = true;
      menu.row = 0;
      menu.deep = false;
      menu.wait = true;
    }
    const open = game.stage === "title" || game.paused;
    if (open && !menu.wait) {
      let list2 = rows(ctx);
      const by = Number(ctx.actionPressed("down")) - Number(ctx.actionPressed("up")), turn = Number(ctx.actionPressed("right")) - Number(ctx.actionPressed("left"));
      if (by) {
        menu.row = (menu.row + by + list2.length) % list2.length;
        play(ctx, "choose");
      }
      const row = list2[Math.min(menu.row, list2.length - 1)];
      if (ctx.actionPressed("back")) {
        if (menu.deep || menu.sure) {
          menu.deep = menu.sure = false;
          menu.row = 0;
        } else if (game.paused) game.paused = false;
      } else if (row.turn && (turn || ctx.actionPressed("confirm"))) {
        row.turn(turn || 1);
        play(ctx, "choose");
      } else if (row.go && ctx.actionPressed("confirm")) {
        row.go();
        play(ctx, "choose");
      }
    }
    menu.wait = false;
    const seen = game.stage === "title" || game.paused, list = seen ? rows(ctx) : [], top = game.stage === "title" && !menu.deep ? 20 : 90;
    image(ctx, "menu", seen && list.length ? "panel" : null, 0, top - (list.length - 1) * 26, 1, [560, list.length * 52 + 44]);
    for (let i = 0; i < 6; i++) {
      const row = list[i], chosen = i === menu.row;
      const y = top - i * 52, color = chosen ? GOLD : PAPER, pair = row?.value !== void 0;
      label(ctx, `row${i}`, row ? chosen && !pair ? `\xB7  ${row.text}  \xB7` : row.text : null, pair ? -210 : 0, y, 28, { color, align: pair ? "left" : "center" });
      label(ctx, `value${i}`, pair ? row.value : null, -44, y, 28, { color, align: "left" });
    }
  }
});
export {
  menu
};
