// Over the game: health, breath, flasks and embers, the foe that is aimed at, what one can do here, and the dark between places.
import { Scalar, type StepContext } from "@haniya/engine";
import { onScreen } from "./camera";
import { DIM, fitInterface, GOLD, halfHeight, halfWidth, ICE, image, label, PAPER } from "./draw";
import { alive } from "./fighters";
import { hero } from "./hero";
import { menu } from "./menu";
import { did, game, journey, kept } from "./state";
import { words } from "./text";
import { world, type Foe } from "./world";

const clock = (s: number) => `${Math.floor(s / 60)}:${String(Math.floor(s % 60)).padStart(2, "0")}`;
/** The part of a bar that was just lost follows slowly. */
const late = { hero: 1, warden: 1 };
export function hudStep(ctx: StepContext): void {
  const half = halfWidth(ctx), tall = halfHeight(ctx), say = words(ctx), w = world, playing = w !== undefined && w.ready && (game.stage === "playing" || game.stage === "resting"), clear = playing && !game.paused, h = w?.hero;
  fitInterface(ctx);
  image(ctx, "dark", game.dark > 0 ? "flat" : null, 0, 0, half * 2 + 8, tall * 2 + 8, [0.004, 0.006, 0.01, Math.round(game.dark * 60) / 60], 30);
  const weak = clear && h ? Scalar.clamp(1 - h.health / (h.most * 0.35), 0, 1) * (0.75 + 0.25 * Math.sin(hero.low * 6)) : 0;
  image(ctx, "edge", weak > 0 || kept.settings.quality > 0 ? "edge" : null, 0, 0, half * 2 + 4, tall * 2 + 4, weak > 0 ? [0.35, 0.01, 0.01, Math.round(weak * 40) / 60] : [0, 0, 0, 0.28], 0);

  const x = -half + 34, wide = h ? h.most * 2.1 : 0, part = h ? h.health / h.most : 0;
  late.hero = part > late.hero ? part : Math.max(part, late.hero - ctx.dt * 0.4);
  image(ctx, "health.back", playing ? "flat" : null, x + wide / 2, 318, wide + 6, 18, [0.015, 0.015, 0.02, 0.75], 1);
  image(ctx, "health.late", playing && late.hero > part ? "flat" : null, x + (wide * late.hero) / 2, 318, wide * late.hero, 12, [0.95, 0.75, 0.45, 0.8], 2);
  image(ctx, "health", playing && part > 0 ? "flat" : null, x + (wide * part) / 2, 318, wide * part, 12, [0.62, 0.075, 0.06, 1], 3);
  const breath = Math.max(0, hero.breath) / 100;
  image(ctx, "breath.back", playing ? "flat" : null, x + 85, 301, 174, 9, [0.015, 0.015, 0.02, 0.75], 1);
  image(ctx, "breath", playing && breath > 0 ? "flat" : null, x + 85 * breath, 301, 170 * breath, 5, hero.breath > 0 ? [0.35, 0.55, 0.22, 1] : [0.4, 0.4, 0.4, 1], 3);
  const j = playing ? journey() : undefined;
  for (let i = 0; i < 5; i++) image(ctx, `flask${i}`, j && i < Math.max(j.flasks, 3 + (did("chest") ? 1 : 0)) ? "flask" : null, x + 12 + i * 27, 274, 26, 26, j && i < j.flasks ? [0.55, 0.85, 0.3, 1] : [0.1, 0.11, 0.12, 0.8], 2);
  image(ctx, "ember", j ? "ember" : null, half - 118, 316, 24, 24, [1, 0.5, 0.16, 1], 2); label(ctx, "embers", j ? `${j.embers}` : null, half - 98, 316, 23, { align: "left" });

  foes(ctx, clear ? w : undefined, say.warden);
  const deed = clear && game.stage === "playing" ? hero.deed : null, told = clear && game.saying > 0 && game.said && game.said !== "warden" ? say.said[game.said] : null;
  const band = (key: string, text: string | null, y: number, size: number) => image(ctx, `${key}.back`, text ? "band" : null, 0, y, text ? ctx.measureText(text, { size }).width + 260 : 1, size * 1.9, [0.01, 0.014, 0.022, 0.62], 1);
  const hint = deed ? `E    ${say.deeds[deed.what]}` : null;
  band("deed", hint, -250, 22); label(ctx, "deed", hint, 0, -250, 22);
  band("told", told, -190, 22); label(ctx, "told", told, 0, -190, 22, { color: PAPER });
  const name = clear && game.stage === "playing" && w!.seconds > 0.4 && w!.seconds < 4.6 ? say.places[w!.place.name] : null, a = name ? Math.round(Math.min(1, (w!.seconds - 0.4) * 1.5, (4.6 - w!.seconds) * 1.5) * 30) / 30 : 0;
  label(ctx, "place", name, 0, 120, 50, { color: [GOLD[0], GOLD[1], GOLD[2], a], spacing: 3 });
  label(ctx, "task", clear && game.stage === "playing" ? task(say.tasks) : null, half - 26, 280, 17, { align: "right", color: DIM });

  const title = game.stage === "title", end = game.stage === "end", fell = game.stage === "fallen" && game.since > 0.9, resting = game.stage === "resting" && game.since > 0.7;
  image(ctx, "sign", title && !menu.deep ? "cairn" : null, 0, 236, 92, 92, GOLD, 8);
  label(ctx, "title", title && !menu.deep ? "C A I R N" : end ? say.end : fell ? say.fell : null, 0, title ? 140 : end ? 40 : 30, title ? 82 : 58, { color: fell ? [0.8, 0.16, 0.12, 1] : GOLD });
  label(ctx, "subtitle", title && !menu.deep ? (menu.sure ? say.sure : say.subtitle) : end ? say.story : resting ? say.rest : null, 0, title ? 66 : end ? -20 : -74, end || title ? 23 : 19, { color: PAPER });
  label(ctx, "stats", end && game.since > 1 && j === undefined ? say.stats(clock(journey().seconds), journey().felled, journey().falls) : null, 0, -84, 21, { color: PAPER });
  image(ctx, "keys.back", title ? "band" : null, 0, -330, 1200, 34, [0.01, 0.014, 0.022, 0.5], 1);
  label(ctx, "keys", title ? say.keys : end && game.since > 2 ? say.thanks : null, 0, -330, 16, { color: DIM });
}
function task(t: ReturnType<typeof words>["tasks"]): string {
  const place = journey().place;
  if (place === "barrow") return t.through;
  if (place === "summit") return did("warden") ? t.light : t.climb;
  return did("stone0") && did("stone1") ? t.door : did("bridge") ? t.stones : t.bridge;
}
function foes(ctx: StepContext, w: typeof world, name: string): void {
  const boss = w?.foes.find((o) => o.f.kind === "warden" && o.awake && o.f.time >= 0 && alive(o.f)), part = boss ? boss.f.health / boss.f.most : 0;
  late.warden = part > late.warden || !boss ? 1 : Math.max(part, late.warden - ctx.dt * 0.12); if (boss && late.warden === 1 && part < 0.95) late.warden = part;
  image(ctx, "warden.back", boss ? "flat" : null, 0, -302, 646, 16, [0.015, 0.015, 0.02, 0.8], 1); image(ctx, "warden.late", boss ? "flat" : null, -320 + 320 * late.warden, -302, 640 * late.warden, 10, [0.95, 0.8, 0.5, 0.8], 2);
  image(ctx, "warden", boss ? "flat" : null, -320 + 320 * part, -302, 640 * part, 10, [0.2, 0.55, 0.85, 1], 3); label(ctx, "warden", boss ? name : null, -320, -280, 20, { align: "left", color: ICE });
  const shown: Foe[] = w ? w.foes.filter((o) => o.f.kind !== "warden" && o.awake && alive(o.f) && (o.f.health < o.f.most || hero.foe === o)).slice(0, 6) : [];
  for (let i = 0; i < 6; i++) {
    const o = shown[i], at = o ? onScreen(ctx, [o.f.at[0], o.f.at[1] + o.f.nature.tall + 0.35, o.f.at[2]]) : null, p = o ? o.f.health / o.f.most : 0, wide = o?.f.kind === "brute" ? 90 : 56;
    image(ctx, `foe${i}.back`, at ? "flat" : null, at?.[0], at?.[1], wide + 4, 8, [0.015, 0.015, 0.02, 0.75], 1); image(ctx, `foe${i}`, at ? "flat" : null, at ? at[0] - (wide * (1 - p)) / 2 : 0, at?.[1], wide * p, 4, [0.62, 0.075, 0.06, 1], 2);
  }
  const aimed = w && hero.foe ? onScreen(ctx, [hero.foe.f.at[0], hero.foe.f.at[1] + hero.foe.f.nature.tall * 0.6, hero.foe.f.at[2]]) : null;
  image(ctx, "aim", aimed ? "aim" : null, aimed?.[0], aimed?.[1], 34, 34, [1, 0.85, 0.6, 0.9], 4);
}
