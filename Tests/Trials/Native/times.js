// Follows work.js (its "export" words may stay): the times and sums that bench.mjs prints for V8.
const median = (v) => v.sort((x, y) => x - y)[v.length >> 1];
const agents = make();
let heights;
const run = (name, f, sum) => {
  const t = [];
  for (let i = 0; i < 180; i++) { const s = now(); f(); t.push(now() - s); }
  print(JSON.stringify({ name, ms: +median(t.slice(60)).toFixed(3), sum: sum() }));
};
run("crowd", () => crowd(agents, 1 / 60), () => agents.reduce((s, o) => s + o.x * 3 + o.y * 5 + o.vx + o.vy, 0));
run("noise", () => { heights = noise(); }, () => heights.reduce((s, v) => s + v, 0));
