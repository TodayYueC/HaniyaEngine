import { defineTest } from "@haniya/engine";

const pixels = function* (t: Parameters<Parameters<typeof defineTest>[1]>[0]) {
  const asked = t.ctx.readTarget("picture");
  yield 1;
  if (asked.state !== "done") throw new Error(asked.state === "failed" ? asked.error.message : asked.state);
  const { width, height, data } = asked.value;
  return (x: number, y: number) => { const i = (Math.round(y * height) * width + Math.round(x * width)) * 4; return [data[i]!, data[i + 1]!, data[i + 2]!] as const; };
};

defineTest("the floor mirrors the box", function* (t) {
  yield 2;
  const at = yield* pixels(t), [r, , b] = at(0.37, 0.69), [r2, , b2] = at(0.55, 0.96);
  const problem = t.ctx.input.nativeProblem("rays");
  if (problem === null) t.ok(r - b > r2 - b2 + 25, `yellow in the mirror image: ${r - b}, and ${r2 - b2} beside it`);
  else t.ok(problem.includes("VK_KHR_ray_query"), `says what is missing: ${problem}`);
});

defineTest("wires follow the shapes and leave the floor alone", function* (t) {
  yield 2;
  const before = yield* pixels(t);
  t.press("wires");
  yield 1;
  const after = yield* pixels(t);
  const changed = (x0: number, x1: number, y0: number, y1: number) => {
    let n = 0;
    for (let x = x0; x < x1; x += 1 / 320) for (let y = y0; y < y1; y += 1 / 180) if (before(x, y).some((v, i) => Math.abs(v - after(x, y)[i]!) > 24)) n++;
    return n;
  };
  t.ok(changed(0.57, 0.66, 0.53, 0.68) > 60, "lines on the ball");
  t.equal(changed(0.4, 0.5, 0.9, 0.99), 0, "none on the floor");
});
