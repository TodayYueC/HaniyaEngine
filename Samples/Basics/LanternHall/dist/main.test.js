import { Light, Transform, defineTest } from "@haniya/engine";
import { LANTERNS } from "./main";
defineTest("every lantern drifts around its place and the camera follows the keys", function* (t) {
  yield 1;
  const places = () => {
    const all = [];
    t.ctx.query([Light, Transform], (q) => {
      for (let i = 0; i < q.count; i++) if (q.Light.kind[i] === "point") all.push(q.Transform.position[i * 3]);
    });
    return all;
  };
  const before = places(), camera = t.ctx.sceneObject("start", "camera"), from = t.ctx.get(camera, Transform).position[0];
  t.equal(before.length, LANTERNS, "lanterns");
  t.hold("right");
  yield 60;
  const moved = places().map((x, i) => Math.abs(x - before[i]));
  t.ok(moved.every((d) => d < 1.8) && moved.some((d) => d > 0.1), "they drift");
  t.ok(t.ctx.get(camera, Transform).position[0] > from + 0.5, "the camera moves to the right");
});
