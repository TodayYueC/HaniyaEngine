// node bench.mjs [work.js]: what V8 needs, and the sums that every candidate has to reproduce.
import { make, crowd, noise } from "./work.js";
const median = (v) => v.sort((x, y) => x - y)[v.length >> 1];
const agents = make();
let heights;
const run = (name, f, sum) => {
  const t = [];
  for (let i = 0; i < 180; i++) { const s = performance.now(); f(); t.push(performance.now() - s); }
  console.log(JSON.stringify({ name, ms: +median(t.slice(60)).toFixed(3), sum: sum() }));
};
run("crowd", () => crowd(agents, 1 / 60), () => agents.reduce((s, o) => s + o.x * 3 + o.y * 5 + o.vx + o.vy, 0));
run("noise", () => { heights = noise(); }, () => heights.reduce((s, v) => s + v, 0));
