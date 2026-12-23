import { MeshInstance, Transform, defineComponent, defineSystem, i32, type ActionBinding, type CanvasTexture, type RenderSettings, type StepContext } from "@haniya/engine";
import { FADED, GOLD, INK, PAPER, Sprite, SpriteName } from "./sprites";
import { words } from "./text";
import { Game, Stage, game } from "./world";

export const Menu = defineComponent("bay.Menu", { row: i32(), page: i32(), waiting: i32(-1), antialias: i32(1), shadows: i32(2), scale: i32(2) });
const SMOOTHING: readonly (readonly [string, RenderSettings["antialias"]])[] = [["—", {}], ["TAA", { taa: true }], ["MSAA 4×", { msaa: 4 }], ["TAA + MSAA 4×", { taa: true, msaa: 4 }], ["FXAA", { fxaa: true }]];
const SCALES = [0.5, 0.75, 1, 1.5, 2];
const STEERING = ["forward", "back", "left", "right", "boost"] as const;

/** What the player chose, as the renderer wants it. */
export function settingsOf(menu: { antialias: number; shadows: number; scale: number }): RenderSettings {
  const shadows = [{ enabled: false }, { distance: 90, cascades: 3, resolution: 1024 }, { distance: 110, cascades: 4, resolution: 2048 }][menu.shadows];
  return { antialias: SMOOTHING[menu.antialias][1], renderScale: SCALES[menu.scale], shadows };
}

const panel = new Sprite("menu", 560, 520, 5, (c: CanvasTexture, state: string) => {
  const { heading, rows, row } = JSON.parse(state) as { heading: string; rows: [string, string][]; row: number };
  c.fillStyle = "rgba(43,34,51,0.35)";
  c.beginPath(); c.roundRect(14, 18, 536, 494, 36); c.fill();
  c.fillStyle = PAPER;
  c.beginPath(); c.roundRect(10, 10, 536, 494, 36); c.fill();
  c.textBaseline = "middle";
  c.textAlign = "center";
  c.fontSize = 40;
  c.fillStyle = "#b8492f";
  c.fillText(heading, 278, 58);
  rows.forEach(([name, value], i) => {
    const y = 124 + i * 56, chosen = i === row;
    if (chosen) { c.fillStyle = "rgba(232,146,58,0.28)"; c.beginPath(); c.roundRect(36, y - 24, 484, 48, 24); c.fill(); }
    c.fontSize = 25;
    c.textAlign = value ? "left" : "center";
    c.fillStyle = INK;
    c.fillText(name, value ? 64 : 278, y);
    if (!value) return;
    c.textAlign = "right";
    c.fillStyle = chosen ? "#b8492f" : FADED;
    c.fillText(chosen ? `‹ ${value} ›` : value, 494, y);
  });
  c.fillStyle = GOLD;
  c.fillRect(218, 88, 120, 4);
});

const shown = (binding: ActionBinding) => (typeof binding === "string" ? binding : binding.input).replace(/^(key|pad|mouse):(Key|Digit)?/, "");

defineSystem({
  name: "bay.menu", writes: [Menu, Game, Transform, MeshInstance, SpriteName], after: ["bay.interface"],
  run(ctx: StepContext) {
    const now = game(ctx);
    if (!now) return;
    const { state, id } = now, menu = ctx.get(id, Menu)!, say = words(ctx);
    let paused = state.paused;
    if (ctx.tick === 1n) ctx.setRenderSettings(settingsOf(menu));
    if (paused && menu.waiting >= 0) {
      // Asked for one frame at least, so that the key which chose the row does not count.
      if (ctx.input.lastInput && !ctx.actionPressed("confirm")) {
        const chosen = ctx.input.lastInput, action = STEERING[menu.waiting];
        if (chosen !== "key:Escape") ctx.rebind(action, [chosen, ...ctx.actionBindings(action).slice(1)]);
        menu.waiting = -1;
      }
    } else if (ctx.actionPressed("menu")) {
      if (paused && menu.page) Object.assign(menu, { page: 0, row: 4 });
      else { paused = !paused; Object.assign(menu, { page: 0, row: 0 }); }
    } else if (paused) {
      const rows = menu.page ? STEERING.length + 2 : 6;
      const move = Number(ctx.actionPressed("menuDown")) - Number(ctx.actionPressed("menuUp")), turn = Number(ctx.actionPressed("menuRight")) - Number(ctx.actionPressed("menuLeft"));
      menu.row = (menu.row + move + rows) % rows;
      const go = ctx.actionPressed("confirm"), step = turn || Number(go);
      if (menu.page) {
        if (go && menu.row < STEERING.length) menu.waiting = menu.row;
        else if (go && menu.row === STEERING.length) for (const action of STEERING) ctx.rebind(action, null);
        else if (go) Object.assign(menu, { page: 0, row: 4 });
      } else if (menu.row >= 1 && menu.row <= 3 && step) {
        const key = (["antialias", "shadows", "scale"] as const)[menu.row - 1], count = [SMOOTHING.length, 3, SCALES.length][menu.row - 1];
        menu[key] = (menu[key] + step + count) % count;
        ctx.setRenderSettings(settingsOf(menu));
      } else if (go) {
        if (menu.row === 0) paused = false;
        else if (menu.row === 4) Object.assign(menu, { page: 1, row: 0 });
        else if (menu.row === 5) ctx.quit();
      }
    }
    ctx.set(id, Menu, menu);
    if (paused !== state.paused) ctx.set(id, Game, { paused });
    ctx.setWindow({ mouseLocked: !paused && state.stage !== Stage.Title });
    if (!paused) return panel.show(ctx, null);
    const names = [say.forward, say.reverse, say.left, say.right, say.boost];
    const rows: [string, string][] = menu.page
      ? [...STEERING.map((a, i): [string, string] => [names[i], menu.waiting === i ? say.press : ctx.actionBindings(a).slice(0, 1).map(shown).join(" ")]), [say.reset, ""], [say.back, ""]]
      : [[say.resume, ""], [say.antialias, menu.antialias ? SMOOTHING[menu.antialias][0] : say.off], [say.shadows, [say.off, say.low, say.high][menu.shadows]], [say.scale, `${SCALES[menu.scale] * 100}%`], [say.keys, ""], [say.quit, ""]];
    panel.show(ctx, JSON.stringify({ heading: menu.page ? say.keys : say.paused, rows, row: menu.row }), [0, 0, 0]);
  },
});
