import { defineTest, type TestContext } from "@haniya/engine";
import { game } from "./game";
import { kept } from "./kept";
import { think } from "./mate";
import { menu } from "./menu";
import type { State } from "./state";

const state = (): State => game.party!.state;
/** A player who sees what is shown and has the keys of a keyboard or the stick of a gamepad. */
function* nights(t: TestContext, until: (s: State) => boolean, steps: number) {
  for (let i = 0; i < steps && !until(state()); i++) {
    const wish = think(state(), 0, 0, true);
    for (const [name, v] of [["right", wish.x], ["left", -wish.x], ["down", wish.z], ["up", -wish.z]] as const) if (v > 0.02) t.hold(name, v); else t.release(name);
    if (wish.use) t.press("use"); if (wish.hit) t.press("hit");
    yield 1;
  }
  for (const name of ["right", "left", "down", "up"] as const) t.release(name);
  t.ok(until(state()), `${state().stage} of night ${state().night}`);
}
defineTest("three nights, with a break after the first one", { maxSteps: 60000 }, function* (t) {
  yield* t.until(() => kept.ready, 100, "the title"); yield 30;
  t.ok(menu.open && !game.party); t.press("confirm"); yield 3;
  t.ok(game.party && !game.party.online && !menu.open, "alone");
  yield* nights(t, (s) => s.stage === "dawn", 30000);
  const home = state().home; t.ok(home >= 2); console.log(`${home} ships after the first night`);
  // Time stands still in the menu of one who plays alone. Then away, and back another day.
  t.press("menu"); yield 3; const since = state().since; yield 60; t.equal(state().since, since);
  t.press("menuUp"); yield 2; t.press("confirm"); yield 3; t.ok(!game.party && menu.open, "back at the title");
  t.press("confirm"); yield 3; t.equal(menu.page, "alone"); t.press("confirm"); yield 3;
  t.equal([state().night, state().home, state().stage], [1, home, "shore"]);
  yield* nights(t, (s) => s.stage === "won", 40000);
  yield 200; console.log(`${state().home} ships, ${state().keepers.map((k) => `${k.fed} fed, ${k.felled} felled`).join("; ")}`);
  t.ok(state().home >= 6); t.equal([kept.journey, kept.best], [null, state().home]);
  yield* nights(t, (s) => s.stage === "night", 2000); t.equal([state().night, state().home], [0, 0], "and once more");
});
defineTest("settings, an address, and nobody there", function* (t) {
  yield* t.until(() => kept.ready, 100, "the title"); yield 30;
  for (let i = 0; i < 3; i++) { t.press("menuDown"); yield 2; }
  t.press("confirm"); yield 2; t.equal(menu.page, "settings");
  const before = kept.settings.quality; t.press("menuDown"); yield 2; t.press("menuRight"); yield 2; t.equal(kept.settings.quality, (before + 1) % 3);
  t.press("menuLeft"); yield 2; t.press("menuUp"); yield 2; t.press("confirm"); yield 2; t.ok(kept.settings.language !== "", "a language"); t.press("cancel"); yield 2;
  t.press("menuDown"); yield 2; t.press("menuDown"); yield 2; t.press("confirm"); yield 3; t.equal(menu.page, "join");
  t.type("127.0.0.1:9x"); yield 3; t.press("erase"); yield 3; t.equal(menu.address, "127.0.0.1:9"); t.press("confirm"); yield 3; t.ok(game.party?.waiting, "looking");
  yield* t.until(() => !game.party, 600, "gives up"); yield 2; t.equal([game.problem, menu.open, kept.address], ["nobody", true, "127.0.0.1:9"]);
});
