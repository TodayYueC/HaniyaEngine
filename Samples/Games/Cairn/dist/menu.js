import { DIM, GOLD, image, label, PAPER } from "./draw";
import { alive } from "./fighters";
import { applySettings, rise, start, toTitle } from "./game";
import { vigorOf } from "./hero";
import { play } from "./sounds";
import { game, journey, kept, save } from "./state";
import { words } from "./text";
import { world } from "./world";
const menu = {
  row: 0,
  /** The settings. */
  deep: false,
  /** Asked whether the old journey may go. */
  sure: false,
  wait: false
};
const costOf = () => 60 + 35 * (journey().vigor + journey().might);
function rows(ctx) {
  const say = words(ctx), s = kept.settings, changed = () => {
    applySettings(ctx);
    save();
  }, dots = (n) => "\u25CF".repeat(n) + "\u25CB".repeat(10 - n), sound = (key) => ({ text: say[key], value: dots(Math.round(s[key] * 10)), turn(by) {
    s[key] = Math.max(0, Math.min(1, Math.round(s[key] * 10 + by) / 10));
    changed();
  } });
  if (menu.deep) return [
    { text: say.language, value: say.name, turn() {
      s.language = say.name === "\u4E2D\u6587" ? "en" : "zh";
      changed();
    } },
    { text: say.quality, value: say.levels[s.quality], turn(by) {
      s.quality = (s.quality + by + 4) % 4;
      changed();
    } },
    { text: say.screen, value: s.fullscreen ? say.on : say.off, turn() {
      s.fullscreen = !s.fullscreen;
      changed();
    } },
    { text: say.speed, value: dots(Math.round(s.speed * 5)), turn(by) {
      s.speed = Math.max(0.2, Math.min(2, Math.round(s.speed * 5 + by) / 5));
      changed();
    } },
    sound("music"),
    sound("effects"),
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
    const goes = kept.journey !== null && !kept.journey.over;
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
  if (game.stage === "resting") {
    const j = journey(), cost = costOf(), buy = (key) => ({ text: say[key], value: `${say.level} ${j[key] + 1}   \xB7   ${cost} ${say.cost}`, dim: j.embers < cost, go() {
      if (j.embers < cost) {
        play(ctx, "wood", void 0, 0.5);
        return;
      }
      j.embers -= cost;
      j[key]++;
      const h = world.hero;
      h.health = h.most = vigorOf();
      play(ctx, "soul");
      play(ctx, "stone", void 0, 0.4);
      save();
    } });
    return [buy("vigor"), buy("might"), { text: say.leave, go() {
      rise(ctx);
    } }];
  }
  return [{ text: say.resume, go() {
    game.paused = false;
  } }, settings, { text: say.title, go() {
    toTitle();
    menu.row = 0;
  } }];
}
function menuStep(ctx) {
  if (game.stage === "end") {
    if (game.since > 2 && ctx.actionPressed("confirm")) {
      toTitle();
      menu.row = 0;
      menu.wait = true;
    }
  } else if (game.stage === "playing" && !game.paused && ctx.actionPressed("menu") && world && alive(world.hero)) {
    game.paused = true;
    menu.row = 0;
    menu.deep = false;
    menu.wait = true;
  }
  const open = game.stage === "title" || game.paused || game.stage === "resting" && game.since > 0.7;
  if (!open) menu.wait = true;
  if (open && !menu.wait) {
    const list2 = rows(ctx), by = Number(ctx.actionPressed("menuDown")) - Number(ctx.actionPressed("menuUp")), turn = Number(ctx.actionPressed("menuRight")) - Number(ctx.actionPressed("menuLeft"));
    if (by) {
      menu.row = (menu.row + by + list2.length) % list2.length;
      play(ctx, "choose");
    }
    const row = list2[Math.min(menu.row, list2.length - 1)];
    if (ctx.actionPressed("cancel")) {
      if (menu.deep || menu.sure) {
        menu.deep = menu.sure = false;
        menu.row = 0;
      } else if (game.paused) game.paused = false;
      else if (game.stage === "resting") rise(ctx);
    } else if (row.turn && (turn || ctx.actionPressed("confirm"))) {
      row.turn(turn || 1);
      play(ctx, "choose");
    } else if (row.go && ctx.actionPressed("confirm")) {
      row.go();
      play(ctx, "choose");
    }
  } else menu.wait = false;
  const seen = game.stage === "title" || game.paused || game.stage === "resting" && game.since > 0.7, list = seen ? rows(ctx) : [], middle = game.stage === "title" ? menu.deep ? 0 : -90 : game.stage === "resting" ? -170 : 0, top = middle + (list.length - 1) * 22;
  image(ctx, "menu", seen ? "band" : null, 0, middle, 1100, list.length * 44 + 56, [0.01, 0.014, 0.022, game.stage === "title" && !menu.deep ? 0.35 : 0.72], 5);
  for (let i = 0; i < 8; i++) {
    const row = list[i], chosen = i === menu.row, y = top - i * 44, color = chosen ? GOLD : row?.dim ? DIM : PAPER, pair = row?.value !== void 0;
    label(ctx, `row${i}`, row ? row.text : null, pair ? -230 : 0, y, 25, { color, align: pair ? "left" : "center" });
    label(ctx, `value${i}`, pair ? row.value : null, 20, y, 23, { color, align: "left" });
    if (i === 0) image(ctx, "chosen", seen ? "band" : null, 0, top - Math.min(menu.row, list.length - 1) * 44, 700, 40, [1, 0.62, 0.25, 0.16], 6);
  }
}
export {
  costOf,
  menu,
  menuStep
};
