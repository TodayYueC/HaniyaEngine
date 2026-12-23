import { Transform, defineTest } from "@haniya/engine";
import { Orbit } from "./main.js";
import { cloud } from "./noise.js";

defineTest("the noise repeats without a seam", function* (t) {
  for (const [y, z] of [[0.13, 0.7], [0.5, 0.21], [0.91, 0.02]] as const) t.near(cloud(0, y, z), cloud(1, y, z), 1e-9, "one side meets the other");
});

defineTest("the camera goes around the cloud, which can be made thicker", function* (t) {
  yield 1;
  const camera = t.ctx.sceneObject("start", "camera")!, before = t.ctx.get(camera, Orbit)!;
  t.hold("right");
  t.hold("thick");
  yield 30;
  const after = t.ctx.get(camera, Orbit)!, [x, , z] = t.ctx.get(camera, Transform)!.position;
  t.near(after.angle - before.angle, 0.5, 0.05, "half a radian in half a second");
  t.ok(after.cover < before.cover, "less of the noise is empty");
  t.near(Math.hypot(x, z), 9, 1e-3, "at the same distance");
});
