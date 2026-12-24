import { MeshInstance, defineTest } from "@haniya/engine";

defineTest("L switches between images and shaders", function* (t) {
  yield 2;
  const shown = () => t.ctx.get(t.ctx.sceneObject("start", "ring")!, MeshInstance)!.materials[0];
  t.equal(shown(), t.ctx.material("mossy"), "the images at first");
  t.press("live");
  yield 2;
  t.equal(shown(), t.ctx.material("mossyLive"), "then the shader");
  t.press("live");
  yield 2;
  t.equal(shown(), t.ctx.material("mossy"), "and back");
});
