import { Transform, defineTest } from "@haniya/engine";
import { Flower, Gardener } from "./main.js";
import { readSave } from "./save.js";

defineTest("what was saved comes back, and nothing else", function* (t) {
  const flowers = () => {
    const out: { age: number; hue: number }[] = [];
    t.ctx.query([Flower], (q) => { for (let i = 0; i < q.count; i++) out.push({ age: q.Flower.age[i]!, hue: q.Flower.hue[i]! }); });
    return out;
  };
  yield 5;
  t.press("plant"); yield 30;
  t.hold("right"); yield 60; t.release("right");
  t.press("plant"); yield 1;
  t.press("save"); yield 1;
  const before = flowers(), place = t.ctx.get(t.ctx.sceneObject("garden", "gardener")!, Transform)!.position;
  yield 5;
  t.hold("down"); t.press("plant"); yield 60; t.release("down");
  const next = flowers();
  t.equal(next.length, 3);
  t.press("load"); yield 3;
  const after = flowers();
  t.equal(after.length, 2);
  t.near(after.map((f) => f.hue), before.map((f) => f.hue), 1e-6);
  t.near(after.map((f) => f.age), before.map((f) => f.age), 0.1);
  t.near(t.ctx.get(t.ctx.sceneObject("garden", "gardener")!, Transform)!.position, place, 0.001);
  t.press("plant"); yield 2;
  t.near(flowers().map((f) => f.hue).sort(), next.map((f) => f.hue).sort(), 1e-6, "the random numbers go on from where they were");
});

defineTest("files of the first version become new ones", function* (t) {
  const flower = (steps: number) => ({ components: { "core.Transform": { position: [1, 0, 2] }, "game.Plant": { steps } } });
  const save = readSave(JSON.stringify({ version: 1, state: { components: ["core.Transform", "game.Plant"], entities: [flower(120), flower(30)] } }));
  t.equal(save, { version: 3, planted: 2, state: { components: ["core.Transform", "game.Flower"], entities: [{ components: { "game.Flower": { age: 2, hue: 0 } } }, { components: { "game.Flower": { age: 0.5, hue: 0.17 } } }] } });
  let refused = "";
  try { readSave('{"version": 9}'); } catch (e) { refused = String(e); }
  t.ok(refused.includes("version 9"), refused);
  yield;
});
void Gardener;
