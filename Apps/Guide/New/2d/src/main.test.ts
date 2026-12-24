import { Transform, defineTest } from "@haniya/engine";

defineTest("the basket moves to the right and stays inside", function* (t) {
  yield 1;
  const basket = t.ctx.sceneObject("sky", "basket")!;
  t.hold("right");
  yield 30;
  t.near(t.ctx.get(basket, Transform)!.position[0], 180, 10, "half a second at 360 units a second");
  yield 60;
  t.release("right");
  t.near(t.ctx.get(basket, Transform)!.position[0], 300, 0.1, "the edge");
});
