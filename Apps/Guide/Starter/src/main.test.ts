import { Transform, defineTest } from "@haniya/engine";

defineTest("the ball rolls to the right and stays there", function* (t) {
  yield 1;
  const ball = t.ctx.sceneObject("yard", "player")!;
  t.hold("right");
  yield 60;
  t.release("right");
  yield 1;
  t.near(t.ctx.get(ball, Transform)!.position[0], 6, 0.2, "one second at 6 units a second");
});
