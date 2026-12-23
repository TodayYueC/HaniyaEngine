import { MeshInstance, Transform, Vec3, defineTest } from "@haniya/engine";
import type { Pending } from "@haniya/engine";
import { seen } from "./main";

const settled = (...all: Pending<unknown>[]) => all.every((p) => p.state !== "waiting");
const value = <T>(p: Pending<T>): T => { if (p.state !== "done") throw new Error(p.state === "failed" ? `${p.error.code}: ${p.error.message}` : p.state); return p.value; };
const refuses = (run: () => unknown, why: string) => { try { run(); } catch (e) { return String(e).includes(why); } return false; };

defineTest("rays find the hills, and the things on them nearest first", function* (t) {
  yield 2;
  const { ctx } = t, hills = ctx.sceneObject("start", "hills")!, sheep = ctx.sceneObject("start", "sheep0")!, [x, y, z] = ctx.get(sheep, Transform)!.position;
  const down = { origin: [x, 20, z] as [number, number, number], direction: [0, -1, 0] as [number, number, number] };
  const all = ctx.raycastAll(down);
  t.equal(all.at(-1)!.entity, hills, "the ground is the last");
  t.ok(all.some((h) => h.entity === sheep) && all[0]!.entity !== hills, "the sheep is in between");
  const ground = ctx.raycast(down, { ignore: all.slice(0, -1).map((h) => h.entity) })!;
  t.ok(ground.entity === hills && Math.abs(ground.point[1] - y) < 0.05 && ground.normal[1] > 0.5, "it stands on the hill");
  t.equal(ctx.raycast({ origin: [0, 20, 0], direction: [0, 1, 0] }), null, "nothing in the sky");
  t.equal(ctx.raycast(down, { maxDistance: 1 }), null, "too far");
  t.ok(refuses(() => ctx.raycast({ origin: [0, 0, 0], direction: [0, 0, 0] }), "direction"), "direction");
});

defineTest("the mouse finds a flower where the wind has bent it", function* (t) {
  const [x, y] = [560, 520].map((v) => Math.round(v * t.ctx.input.width / 1280)) as [number, number];
  t.mouse(x, y);
  for (let i = 0; i < 200 && seen.flower === null; i++) yield 1;
  t.ok(seen.flower !== null && t.ctx.get(seen.flower, MeshInstance)!.params[0] === 1, "it glows");
  const found = t.ctx.pick(x, y), beside = t.ctx.pick(5, 5), outside = t.ctx.pick(-10, 5);
  yield 1;
  t.ok(settled(found, beside, outside), "answered in the next step, without a clock");
  const { entity, point, distance } = value(found)!, camera = t.ctx.get(t.ctx.sceneObject("start", "camera")!, Transform)!.position;
  t.equal(entity, seen.flower!);
  t.ok(Math.abs(Vec3.distance(point!, camera) - distance!) < 1e-3 && Math.abs(Vec3.distance(point!, t.ctx.get(entity, Transform)!.position)) < 3, "at the place where it is drawn");
  t.equal(value(beside), null, "the sky");
  t.equal(value(outside), null, "not in the window");
});

defineTest("what is drawn and computed can be read", function* (t) {
  yield 5;
  const { ctx } = t, { width, height } = ctx.input;
  t.ok(seen.brightness > 0.05 && seen.brightness < 3, `brightness ${seen.brightness}`);
  const picture = ctx.readTarget("picture"), corner = ctx.readTarget("picture", { x: width - 2, y: 0, width: 2, height: 3 });
  const colour = ctx.readTarget("sceneColor", { x: 1, y: 1, width: 4, height: 4 }), depth = ctx.readTarget("sceneDepth"), nothing = ctx.readTarget("no such target");
  const beyond = ctx.readTarget("picture", { x: width, width: 1 });
  yield 1;
  const p = value(picture), c = value(corner), d = value(depth), s = value(colour);
  t.ok(p.width === width && p.height === height && p.channels === 4 && p.data instanceof Uint8Array && p.data.length === width * height * 4, "all of it");
  for (let row = 0; row < 3; row++) for (let i = 0; i < 8; i++) t.equal(c.data[row * 8 + i], p.data[(row * width + width - 2) * 4 + i], "the corner");
  t.ok(s.data instanceof Float32Array && s.data.length === 64 && s.data[2]! > 0.1, "linear colour");
  t.ok(d.channels === 1 && d.data[0] === 1 && d.data[(height - 1) * d.width]! < 1, "the sky is far, the ground is not");
  t.ok(nothing.state === "failed" && /no such target/.test(nothing.error.message), "an unknown target");
  t.ok(beyond.state === "failed" && /outside/.test(beyond.error.message), "beyond the edge");
});

defineTest("a photo hangs on the board", function* (t) {
  yield 5;
  t.press("photo");
  yield 4;
  t.equal(seen.photos, 1);
  const board = t.ctx.sceneObject("start", "board")!;
  t.equal(t.ctx.children(board).length, 4);
});
