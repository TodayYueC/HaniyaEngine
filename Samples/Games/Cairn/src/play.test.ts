// Plays the whole journey with the inputs that players have: finds the way, fights what stands on it, rests, and lights the beacon.
import { defineTest, type TestContext, type Vec3 } from "@haniya/engine";
import { nav } from "@haniya/navigation-recast";
import { STEPS } from "./barrow";
import { alive, along } from "./fighters";
import { hero } from "./hero";
import { costOf, menu } from "./menu";
import { did, flat, game, journey, kept, turnTo } from "./state";
import { threatens } from "./shots";
import { WINCH } from "./vale";
import { world, type Foe } from "./world";

type Run = Generator<number, void, unknown>;
const KEYS = ["ahead", "back", "left", "right"] as const;
const me = () => world!.hero;
const still = (t: TestContext) => { for (const k of KEYS) t.release(k); };
/** Holds the keys that lead that way, as the camera stands. */
function steer(t: TestContext, to: Vec3): void {
  const h = me(), off = turnTo(hero.yaw + Math.PI, Math.atan2(to[0] - h.at[0], to[2] - h.at[2])), z = Math.cos(off), x = -Math.sin(off);
  still(t);
  if (Math.abs(z) > 0.02) t.hold(z > 0 ? "ahead" : "back", Math.abs(z)); if (Math.abs(x) > 0.02) t.hold(x > 0 ? "right" : "left", Math.abs(x));
}
const enemy = (within = 9): Foe | undefined => world!.foes.filter((o) => o.awake && alive(o.f) && o.mind !== "sleep" && flat(o.f.at, me().at) < within && Math.abs(o.f.at[1] - me().at[1]) < 2.5).sort((a, b) => flat(a.f.at, me().at) - flat(b.f.at, me().at))[0];
/** Whether a blow is about to land here. */
function danger(): boolean {
  const h = me();
  return threatens(h.at, 0.16) || world!.foes.some(({ f }) => { if (!alive(f) || !f.act || f.act === "Cast" || !["Swipe", "Slam", "Sweep"].includes(f.act)) return false; const left = ((f.kind === "warden" ? 0.52 : 0.51) - along(f)) * 1.7; return left > 0 && left < 0.2 && flat(f.at, h.at) < (f.kind === "warden" ? 7.5 : f.kind === "brute" ? 4.6 : 3.6); });
}
/** One step of a fight. */
function fight(t: TestContext, o: Foe): void {
  const h = me(), { f } = o, far = flat(f.at, h.at) - f.nature.radius;
  still(t);
  if (hero.foe !== o && t.step % 9 === 0) t.press("aim");
  if (danger() && hero.breath > 5 && h.act !== "Roll") {
    // Past the blow, to the side of the foe.
    if (hero.foe) { t.hold("right"); if (far > 1) t.hold("ahead", 0.7); } t.press("roll"); return;
  }
  // After a blow of a large one there is time: to drink, or to cut.
  const large = f.kind === "warden" || f.kind === "brute", calm = !large || (f.act !== "" && f.act !== "Roar" && along(f) > 0.64) || (o.mind === "chase" && (f.kind === "warden" ? o.wait > 0.3 : o.next > 0.45)) || f.act === "Cast";
  if (h.health < h.most * 0.5 && journey().flasks > 0) { if (h.act === "Drink") return; if (calm && (far > 2 || large)) { t.press("heal"); return; } if (!large) { t.hold("back"); if (t.step % 40 === 0) t.press("roll"); return; } }
  if (!calm && far < 3.5) { if (f.act && hero.foe) t.hold("right", 0.6); return; }
  if (far > 1.5) { steer(t, f.at); return; }
  if (hero.breath > 34 && !h.act) t.press("light"); else if (h.act.startsWith("Cut") && hero.breath > 45) t.press("light");
}
/** Goes to a place along the ground, and does away with whoever comes. */
function* walk(t: TestContext, to: Vec3, near = 1, steps = 15000, enough = () => false): Run {
  let way = nav.path(me().at, to, { reach: 3 }), at = 1, still_ = 0, last = me().at;
  const here = world;
  for (let i = 0; i < steps; i++) {
    if (world !== here || !world!.ready) { still(t); if (journey().hearth >= 0 || game.stage !== "playing") { for (let n = 0; n < 700 && !(world?.ready && game.stage === "playing" && game.dark < 0.5); n++) yield 1; } if (world !== here) { yield* walk(t, to, near, steps - i, enough); return; } }
    if (enough()) { still(t); return; }
    const h = me(), foe = enemy();
    if (game.stage !== "playing" || !alive(h)) { still(t); yield 1; continue; }
    if (foe) { fight(t, foe); yield 1; way = null; continue; }
    if (hero.foe && t.step % 9 === 0) t.press("aim");
    if (flat(h.at, to) < near && Math.abs(h.at[1] - to[1]) < 2) { still(t); return; }
    if (h.health < h.most * 0.5 && journey().flasks > 0 && !h.act) { t.press("heal"); still(t); yield 20; continue; }
    if (!way || !nav.valid(way) || still_ > 45) { way = nav.path(h.at, to, { reach: 3 }); at = 1; still_ = 0; if (!way) { still(t); yield 10; continue; } }
    while (at < way.points.length - 1 && flat(way.points[at]!, h.at) < 0.6) at++;
    steer(t, way.points[at] ?? to);
    still_ = flat(last, h.at) < 0.02 ? still_ + 1 : 0; last = h.at;
    yield 1;
  }
  t.fail(`never came to ${to.map((v) => v.toFixed(1))}: at ${me().at.map((v) => v.toFixed(1))}, ${game.stage}, health ${me().health}, foes ${JSON.stringify(world!.foes.filter((o) => o.awake).map((o) => [o.f.kind, o.mind, o.f.at.map((v) => +v.toFixed(1))]))}, way ${JSON.stringify(way?.points.slice(at, at + 3))} ${way?.complete}`);
}
/** Until all of a group are gone. */
function* clear(t: TestContext, group: string, at: Vec3): Run {
  for (let n = 0; n < 12 && world!.foes.some((o) => o.spot.group === group && alive(o.f)); n++) { const o = world!.foes.find((f) => f.spot.group === group && alive(f.f))!; yield* walk(t, o.awake ? o.f.at : at, 1.4, 6000); yield 5; }
  t.ok(!world!.foes.some((o) => o.spot.group === group && alive(o.f)), `${group} is clear`);
}
function* use(t: TestContext, what: string): Run { still(t); for (let i = 0; i < 90 && hero.deed?.what !== what; i++) yield 1; t.equal(hero.deed?.what, what, "what can be done here"); t.press("use"); yield 2; }
/** Rests, and spends what was gained. */
function* fire(t: TestContext, i: number): Run {
  yield* walk(t, world!.place.hearths[i]!, 1.2); yield* use(t, "rest"); t.equal(game.stage, "resting"); yield 60; console.log(`${t.step}: at the fire ${i} of ${world!.place.name}, ${journey().falls} falls, ${journey().embers} embers, vigour ${journey().vigor}, might ${journey().might}`);
  for (let n = 0; n < 6 && journey().embers >= costOf(); n++) { const row = journey().vigor <= journey().might ? 0 : 1; while (menu.row !== row) { t.press("menuDown"); yield 3; } t.press("confirm"); yield 4; }
  t.press("cancel"); yield 3; t.equal(game.stage, "playing", "up from the fire"); yield 20;
}
function* arrive(t: TestContext, place: string): Run {
  for (let i = 0; i < 900 && !(world?.ready && world.place.name === place && game.stage === "playing" && game.dark < 0.3); i++) yield 1;
  t.equal(world?.place.name, place, "the next place");
}
function* begin(t: TestContext): Run { while (!kept.ready || !world?.ready || game.dark > 0.2) yield 1; t.press("confirm"); yield 2; }
/** Over the stones that fall, without stopping. */
function* steps(t: TestContext): Run {
  yield* walk(t, [STEPS[0]![0] * 0.6, 3, -71.2], 0.35);
  for (const [x, z] of [...STEPS, [0, -90.6] as const]) for (let i = 0; i < 90 && flat(me().at, [x, 0, z]) > 0.55; i++) { steer(t, [x, 0, z]); if (me().at[1] < 0 || !alive(me())) return; yield 1; }
}

defineTest("from the valley to the beacon", { maxSteps: 90000 }, function* (t) {
  yield* begin(t); yield* arrive(t, "vale");
  yield* fire(t, 0);
  yield* walk(t, [WINCH[0] + 1.7, 0, WINCH[1]].map((v, i) => (i === 1 ? 6 : v)) as Vec3, 0.7); yield* clear(t, "hill", [WINCH[0], 6, WINCH[1]]);
  yield* walk(t, [WINCH[0] + 1.7, 6, WINCH[1]], 0.6);
  for (let i = 0; i < 6 && !did("bridge"); i++) { steer(t, [WINCH[0], 6, WINCH[1]]); yield 8; still(t); t.press("light"); yield 50; }
  t.ok(did("bridge"), "a blow frees the bridge"); yield 200;
  yield* fire(t, 1);
  for (const i of [0, 1]) { const deed = world!.deeds.filter((d) => d.what === "wake")[i]!; yield* clear(t, i ? "east" : "west", deed.at); yield* walk(t, deed.at, 1); yield* use(t, "wake"); t.ok(did(`stone${i}`)); yield 90; }
  yield* walk(t, world!.deeds.find((d) => d.what === "enter")!.at, 1.6); yield* use(t, "enter"); yield* arrive(t, "barrow");
  yield* fire(t, 0);
  yield* walk(t, [0, 0, -38], 1); yield* clear(t, "hall", [0, 0, -40]); t.ok(did("hall"), "the hall is open"); yield 100;
  yield* walk(t, [16, 0, -44.5], 0.8); yield* use(t, "take"); t.ok(did("chest")); yield 60;
  yield* fire(t, 1);
  // Whoever is pushed off the ledge begins again before the pit.
  const before = () => world!.ready && me().at[2] > -88, foes = () => world!.foes.filter((o) => o.spot.group === "ledge" && alive(o.f));
  for (let n = 0; n < 8 && (before() || foes().length > 0); n++) { if (before()) yield* steps(t); const o = foes()[0]; if (o) yield* walk(t, o.f.at, 1.4, 5000, () => before() || !alive(o.f)); yield 5; }
  yield* walk(t, [0, 3, -91.6], 1.2); yield* use(t, "enter"); yield* arrive(t, "summit");
  yield* fire(t, 0); yield* fire(t, 1);
  yield* walk(t, [0, 20, -27], 2);
  for (let i = 0; i < 40000 && !did("warden"); i++) {
    const o = world?.ready ? world.foes.find((f) => f.f.kind === "warden") : undefined;
    if (!o || game.stage !== "playing" || !alive(me())) still(t); else if (!o.awake) { yield* walk(t, [0, 20, -27], 2); } else if (alive(o.f)) fight(t, o); else still(t);
    yield 1;
  }
  t.ok(did("warden"), "the warden is beaten"); yield 200;
  yield* walk(t, world!.deeds.find((d) => d.what === "light")!.at, 1.6); yield* use(t, "light");
  yield* t.until(() => game.stage === "end", 1500, "the end"); t.ok(journey().over); yield 200;
  t.press("confirm"); yield* t.until(() => game.stage === "title" && game.dark < 0.2, 400, "back at the title");
});

defineTest("the journey goes on after the title, and a new one asks first", function* (t) {
  yield* begin(t); yield* arrive(t, "vale"); yield* fire(t, 0);
  t.press("menu"); yield 3; t.ok(game.paused, "the menu stops the game");
  const seconds = journey().seconds; yield 60; t.equal(journey().seconds, seconds, "time stands still");
  t.press("menuUp"); yield 3; t.press("confirm"); yield* t.until(() => game.stage === "title" && game.dark < 0.2, 600, "the title");
  t.press("menuDown"); yield 3; t.press("confirm"); yield 3; t.ok(menu.sure, "asks before the old journey is lost");
  t.press("cancel"); yield 3; t.press("confirm"); yield 2; yield* arrive(t, "vale");
  t.equal(journey().hearth, 0); t.ok(journey().seconds >= seconds, "the same journey"); t.ok(flat(me().at, world!.place.hearths[0]!) < 1.5, "wakes at the fire");
});
