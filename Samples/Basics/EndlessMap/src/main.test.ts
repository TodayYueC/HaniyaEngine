import { Transform, defineTest } from "@haniya/engine";
import { Land } from "./main.js";
import { heightAt } from "./terrain.js";

defineTest("the land is made ahead of the walker and stays the same size", function* (t) {
  yield 60;
  t.hold("forward");
  for (let i = 0; i < 20; i++) {
    yield 60;
    const z = t.ctx.get(t.ctx.sceneObject("start", "walker")!, Transform)!.position[2], pieces: number[] = [];
    t.ctx.query([Land], (q) => pieces.push(...q.Land.cz));
    t.ok(pieces.length >= 9 * 9 && pieces.length <= 11 * 11, `${pieces.length} pieces: what is behind is gone`);
    t.equal(pieces.filter((cz) => cz === Math.floor(z / 48) - 3).length, 9, "what is ahead is there");
  }
  const [x, y, z] = t.ctx.get(t.ctx.sceneObject("start", "walker")!, Transform)!.position;
  t.near(z, -240, 1, "20 seconds at 12 metres a second");
  t.near(y, heightAt(x, z, 7) + 0.9, 0.01, "on the ground");
});
