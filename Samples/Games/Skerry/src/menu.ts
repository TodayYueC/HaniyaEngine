// Title, joining, settings and the menu during a game: a list of rows, moved through with keys or a gamepad.
import type { StepContext } from "@haniya/engine";
import { GOLD, image, label, PAPER } from "./draw";
import { applySettings, begin, game, leave } from "./game";
import { kept, save } from "./kept";
import { play } from "./sounds";
import { words } from "./text";

type Page = "first" | "settings" | "join" | "alone" | "host";
export const menu = { open: true, page: "first" as Page, row: 0, address: "" };
interface Row { text: string; value?: string; go?(): void; turn?(by: number): void }
const turnTo = (page: Page, row = 0): void => { menu.page = page; menu.row = row; };

function rows(ctx: StepContext): Row[] {
  const say = words(ctx), s = kept.settings, changed = () => { applySettings(ctx); save(); }, dots = (n: number) => "●".repeat(n) + "○".repeat(10 - n);
  const sound = (key: "music" | "effects"): Row => ({ text: say[key], value: dots(Math.round(s[key] * 10)), turn(by) { s[key] = Math.max(0, Math.min(1, Math.round(s[key] * 10 + by) / 10)); changed(); } }), back: Row = { text: say.back, go() { turnTo("first"); } };
  if (menu.page === "settings") return [
    { text: say.language, value: say.name, turn() { s.language = say.name === "中文" ? "en" : "zh"; changed(); } },
    { text: say.quality, value: say.levels[s.quality]!, turn(by) { s.quality = ((s.quality + by + 3) % 3) as 0; changed(); } },
    { text: say.screen, value: s.fullscreen ? say.on : say.off, turn() { s.fullscreen = !s.fullscreen; changed(); } }, sound("music"), sound("effects"), back,
  ];
  if (menu.page === "join") return [{ text: say.address, value: `${menu.address}${ctx.tick % 60n < 30n ? "|" : " "}` }, { text: say.connect, go() { const at = menu.address.trim(); if (at) begin(ctx, "join", false, at); } }, back];
  if (menu.page === "alone" || menu.page === "host") { const how = menu.page; return [{ text: say.go((kept.journey?.night ?? 0) + 1), go() { begin(ctx, how, true); } }, { text: say.fresh, go() { begin(ctx, how); } }, back]; }
  const settings: Row = { text: say.settings, go() { turnTo("settings"); } }, start = (how: "alone" | "host") => () => { if (kept.journey) turnTo(how); else begin(ctx, how); };
  if (game.party) return [{ text: say.resume, go() { menu.open = false; } }, settings, { text: say.leave, go() { leave(); menu.row = 0; } }];
  return [{ text: say.alone, go: start("alone") }, { text: say.host, go: start("host") }, { text: say.join, go() { menu.address = kept.address; turnTo("join"); } }, settings, { text: say.quit, go() { ctx.quit(); } }];
}

export function menuStep(ctx: StepContext): void {
  const had = game.party;
  if (!menu.open) { if (!had) { menu.open = true; turnTo("first"); } else if (ctx.actionPressed("menu")) { menu.open = true; turnTo("first"); play(ctx, "choose"); } }
  else {
    const typing = menu.page === "join" && menu.row === 0, list = rows(ctx), pressed = (menuName: "menuDown" | "menuUp", name: "down" | "up") => Number(ctx.actionPressed(menuName) || (!typing && ctx.actionPressed(name))), by = pressed("menuDown", "down") - pressed("menuUp", "up"), turn = Number(ctx.actionPressed("menuRight")) - Number(ctx.actionPressed("menuLeft"));
    if (typing) { menu.address = (menu.address + ctx.input.text.replace(/[^\w.:\-\[\]]/g, "")).slice(0, 60); if (ctx.actionPressed("erase")) menu.address = menu.address.slice(0, -1); }
    if (by) { menu.row = (menu.row + by + list.length) % list.length; play(ctx, "choose"); }
    const row = list[Math.min(menu.row, list.length - 1)]!;
    if (ctx.actionPressed("cancel")) { if (menu.page !== "first") turnTo("first"); else if (had) menu.open = false; }
    else if (typing && ctx.actionPressed("confirm")) list[1]!.go!();
    else if (row.turn && (turn || ctx.actionPressed("confirm"))) { row.turn(turn || 1); play(ctx, "choose"); }
    else if (row.go && ctx.actionPressed("confirm")) { row.go(); play(ctx, "choose"); }
  }
  const edits = menu.open && menu.page === "join" && menu.row === 0;
  if (ctx.input.textInput !== edits) ctx.setTextInput(edits ? { x: ctx.input.width / 2, y: ctx.input.height / 2, width: 300, height: 30 } : null);
  const list = menu.open ? rows(ctx) : [], first = !game.party && menu.page === "first", middle = game.party ? 0 : first ? -118 : -90, top = middle + ((list.length - 1) * 42) / 2;
  image(ctx, "menu", menu.open ? "band" : null, 0, middle, 1050, list.length * 42 + 50, [0.008, 0.02, 0.03, 0.78], 5);
  for (let i = 0; i < 7; i++) {
    const row = list[i], pair = row?.value !== undefined, color = i === menu.row ? GOLD : PAPER;
    label(ctx, `row${i}`, row ? row.text : null, pair ? -230 : 0, top - i * 42, 24, { color, align: pair ? "left" : "center" }); label(ctx, `value${i}`, pair ? row.value! : null, 20, top - i * 42, 22, { color, align: "left" });
  }
  image(ctx, "chosen", menu.open ? "band" : null, 0, top - Math.min(menu.row, list.length - 1) * 42, 640, 38, [0.9, 0.55, 0.15, 0.22], 6);
}
