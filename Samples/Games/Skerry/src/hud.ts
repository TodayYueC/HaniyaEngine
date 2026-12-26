// Over the game: the light, the ships of the night, who is there, what to do now, and the words of the morning.
import { Quat, Vec3, type StepContext } from "@haniya/engine";
import { DIM, fitInterface, GOLD, halfWidth, image, label, PAPER, RED } from "./draw";
import { FOV, game } from "./game";
import { BELL, far, GIFTS, height, washed } from "./isle";
import { kept } from "./kept";
import { menu } from "./menu";
import { BRIGHT, NIGHTS, OLD, SHIPS, WARNING, type State } from "./state";
import { words } from "./text";

function onScreen(ctx: StepContext, at: Vec3): [number, number] {
  const p = Quat.rotate(Quat.invert(game.turn), Vec3.sub(at, game.eye)), k = 360 / Math.tan(FOV / 2);
  return [(p[0] / -p[2]) * k, (p[1] / -p[2]) * k];
}
type Say = ReturnType<typeof words>;
let told = "", telling = 0, together = false;
function hint(s: State, n: 0 | 1, say: Say): string | null {
  const k = s.keepers[n]; if (k.sea > 0 || k.stun > 0) return null;
  if (k.load) return say.use.drop;
  if ((s.stage === "shore" || s.stage === "won") && far(k, BELL) < 1.7) return say.use.ring;
  if (s.stage === "dawn" && !k.given) { const g = GIFTS.findIndex((at) => far(k, at) < 1.3); return g < 0 ? null : `${say.use.gift}   ·   ${say.gifts[g]}`; }
  const near = s.cargo.filter((c) => (c.barrel ? (c.by & (1 << n)) === 0 : c.by === 0) && far(c, k) < (c.barrel ? 1.7 : 1.4)).sort((a, b) => far(a, k) - far(b, k))[0];
  return near ? (near.barrel ? (near.by ? say.use.help : say.use.lift) : say.use.take) : null;
}
function task(s: State, n: 0 | 1, say: Say): [string, boolean] | null {
  const t = say.tasks, k = s.keepers[n];
  if (s.stage === "shore") return [t.shore, false];
  if (s.stage === "won") return [say.again, false];
  if (s.stage === "dawn") return [k.given ? t.dawnWait : t.dawn, false];
  if (s.stage !== "night") return null;
  if (s.wave >= 0 && s.wave < WARNING + 0.4 && washed(k.x, k.z, s.side)) return [t.wave, true];
  const next = SHIPS.findIndex((at, i) => s.ships[i] === 0 && at * NIGHTS[s.night]! > s.since), left = next < 0 ? 99 : SHIPS[next]! * NIGHTS[s.night]! - s.since;
  if (left < 14 && s.fuel < BRIGHT) return [t.low, true];
  if (s.foes.some((f) => f.kind === OLD)) return [t.old, false];
  return s.cargo.some((c) => c.barrel) ? [t.barrel, false] : [t.feed, false];
}
export function hudStep(ctx: StepContext, s: State): void {
  const p = game.party, say = words(ctx), half = halfWidth(ctx), on = p !== null && !p.waiting, n = p?.me ?? 0, night = on && (s.stage === "night"), clear = on && !menu.open;
  const first = !p && menu.page === "first";
  fitInterface(ctx);
  image(ctx, "sign", first ? "tower" : null, 0, 262, 108, 108, GOLD, 8); label(ctx, "title", first ? "SKERRY" : null, 0, 158, 84, { color: PAPER, spacing: 14 });
  label(ctx, "subtitle", !p && game.problem ? say.problems[game.problem] : first ? say.subtitle : !p && menu.page === "join" ? say.type : null, 0, first ? 88 : 60, 21, { color: game.problem ? GOLD : PAPER });
  label(ctx, "keys", !p || (on && s.stage === "shore" && !menu.open) ? say.keys : null, 0, -330, 16, { color: DIM }); image(ctx, "keys.back", !p || (on && s.stage === "shore" && !menu.open) ? "band" : null, 0, -330, 1000, 32, [0.008, 0.02, 0.03, 0.6], 1);
  label(ctx, "best", first && kept.best > 0 ? say.wonMore(kept.best) : null, half - 26, 330, 16, { align: "right", color: DIM });

  // The oil: the mark is what a ship needs.
  const x = -half + 40, part = s.fuel / 100, weak = s.fuel < BRIGHT, high = 220;
  image(ctx, "oil.sign", night ? "drop" : null, x, 322, 30, 30, weak && ctx.tick % 40n < 20n ? RED : GOLD, 2);
  image(ctx, "oil.back", night ? "flat" : null, x, 186, 20, high + 6, [0.008, 0.02, 0.03, 0.85], 1); image(ctx, "oil", night && part > 0 ? "flat" : null, x, 186 - high / 2 + (high * part) / 2, 14, high * part, weak ? RED : [0.85, 0.5, 0.12, 1], 2);
  image(ctx, "oil.mark", night ? "flat" : null, x, 186 - high / 2 + (high * BRIGHT) / 100, 30, 3, PAPER, 3);
  const long = NIGHTS[Math.min(2, s.night)]!, wide = 420;
  image(ctx, "way", night ? "flat" : null, 0, 326, wide, 4, [0.75, 0.72, 0.62, 0.5], 1); image(ctx, "now", night ? "drop" : null, -wide / 2 + (wide * Math.min(s.since, long)) / long, 326, 18, 18, GOLD, 4);
  for (let i = 0; i < 3; i++) image(ctx, `ship${i}`, night ? "ship" : null, -wide / 2 + wide * SHIPS[i]!, 326, 34, 34, s.ships[i] === 1 ? GOLD : s.ships[i] === 2 ? [0.35, 0.1, 0.08, 1] : PAPER, 3);

  const names = on ? `${p.together ? `${say.other}   ${say.ping(Math.round(p.ping * 1000))}` : say.mate}` : null;
  label(ctx, "other", names, half - 26, 326, 17, { align: "right", color: DIM });
  if (on && p.online && p.together !== together) { together = p.together; if (p.hosting) { told = together ? say.came : say.left; telling = 4; } }
  telling -= ctx.dt; if (!on) { telling = 0; together = false; }
  const waits = p && p.waiting ? (p.begun ? say.lost : say.looking) : null, harbour = on && p.hosting && !p.together ? (p.port ? say.hostAt(p.addresses[0] ?? `127.0.0.1:${p.port}`) : say.opening) : null;
  label(ctx, "harbour", harbour, half - 26, 300, 17, { align: "right", color: GOLD });
  const band = (key: string, text: string | null, y: number, size: number, color = PAPER) => { image(ctx, `${key}.back`, text ? "band" : null, 0, y, text ? ctx.measureText(text, { size }).width + 260 : 1, size * 1.9, [0.008, 0.02, 0.03, 0.72], 1); label(ctx, key, text, 0, y, size, { color }); };
  // Which one is me, until the first night has begun.
  const at = on && s.stage === "shore" && clear ? onScreen(ctx, [s.keepers[n].x, height(s.keepers[n].x, s.keepers[n].z) + 2.3, s.keepers[n].z]) : null;
  label(ctx, "me", at ? `${say.you}\n▼` : null, at?.[0], at?.[1], 17, { color: GOLD });
  const does = clear ? hint(s, n, say) : null, now = clear ? task(s, n, say) : null;
  band("hint", does ? `E    ${does}` : null, -230, 21); band("task", waits ?? now?.[0] ?? null, waits ? 0 : 288, waits ? 26 : 18, now?.[1] && !waits ? GOLD : PAPER); band("told", telling > 0 && clear ? told : null, -280, 19, GOLD);

  const big = !clear ? null : s.stage === "night" && s.since < 3.4 ? say.night(s.night) : s.stage === "dawn" && s.since < 5 ? say.dawn : s.stage === "won" ? say.won : s.stage === "dark" ? say.dark : null;
  const all = s.keepers[0], sum = all.fed + s.keepers[1].fed, felled = all.felled + s.keepers[1].felled;
  band("big", big, 130, 50, s.stage === "dark" ? [0.85, 0.35, 0.22, 1] : PAPER);
  band("more", big && s.stage === "dark" ? say.darkMore : big && s.stage === "won" ? `${say.wonMore(s.home)}      ${say.stats(sum, felled)}` : null, 70, 21);
}
