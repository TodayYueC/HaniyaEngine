import { Mat4, Quat, Transform, defineTest } from "@haniya/engine";
import { above, mirrored } from "./main";

defineTest("the mirrored camera sees a point where the camera sees its reflection, and nothing below the water", function* (t) {
  yield 1;
  const position = [3, 4, 9] as const, pitch = -0.2, yaw = 0.3, below = mirrored(position, pitch, yaw), projection = above(below);
  const see = (m: number[], from: { position?: any; rotation?: any }, p: [number, number, number]) => Mat4.transformPoint(Mat4.multiply(m, Mat4.invert(Mat4.fromTransform(from))!), p);
  const through = see(projection, below, [1, 2, -3]), direct = see(Mat4.perspective(0.75, 16 / 9, 0.1, 200), { position, rotation: Quat.fromEuler(pitch, yaw, 0) }, [1, -2, -3]);
  t.ok(Math.abs(through[0] - direct[0]) < 1e-6 && Math.abs(through[1] + direct[1]) < 1e-6, "the same place in the picture, upside down");
  t.ok(through[2] > 0 && through[2] < 1, "above the water");
  t.ok(see(projection, below, [1, -0.5, -3])[2] < 0, "below the water");
});

defineTest("the camera goes around the pond", function* (t) {
  yield 1;
  const camera = t.ctx.sceneObject("start", "camera")!, from = t.ctx.get(camera, Transform)!.position[0];
  t.hold("right");
  yield 30;
  t.ok(t.ctx.get(camera, Transform)!.position[0] > from + 1, "to the right");
});
