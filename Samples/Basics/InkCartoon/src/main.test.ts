import { Transform, defineTest } from "@haniya/engine";

defineTest("the hero walks and turns where it goes", function* (t) {
  yield 1;
  const hero = t.ctx.sceneObject("start", "hero")!, from = t.ctx.get(hero, Transform)!.position;
  t.hold("right");
  yield 60;
  const { position, rotation } = t.ctx.get(hero, Transform)!;
  t.near(position[0] - from[0], 4, 0.1, "four units in a second");
  t.near(position[2], from[2], 1e-4, "straight on");
  t.near(2 * Math.atan2(rotation[1], rotation[3]), Math.PI / 2, 0.01, "facing right");
});
