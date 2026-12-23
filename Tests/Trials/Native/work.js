// The two pieces of D-010, section 3, exactly as they were measured there. Not to be written faster:
// they stand for what games do, and every candidate has to run them as they are.
export const N = 2000;
export function make() {
  const a = [];
  let s = 1;
  const r = () => (s = (s * 16807) % 2147483647) / 2147483647;
  for (let i = 0; i < N; i++) a.push({ x: r() * 200, y: r() * 200, vx: r() - 0.5, vy: r() - 0.5, hp: 100, state: 0 });
  return a;
}
export function crowd(a, dt) {
  const grid = new Map();
  for (const o of a) { const k = ((o.x / 5) | 0) * 1000 + ((o.y / 5) | 0); const c = grid.get(k); if (c) c.push(o); else grid.set(k, [o]); }
  for (const o of a) {
    const gx = (o.x / 5) | 0, gy = (o.y / 5) | 0;
    let ax = 0, ay = 0;
    for (let i = gx - 1; i <= gx + 1; i++) for (let j = gy - 1; j <= gy + 1; j++) {
      const c = grid.get(i * 1000 + j); if (!c) continue;
      for (const p of c) { if (p === o) continue; const dx = o.x - p.x, dy = o.y - p.y, d = dx * dx + dy * dy; if (d < 25 && d > 0) { ax += dx / d; ay += dy / d; } }
    }
    o.vx = (o.vx + ax * dt) * 0.98; o.vy = (o.vy + ay * dt) * 0.98;
    o.x = Math.min(200, Math.max(0, o.x + o.vx * dt)); o.y = Math.min(200, Math.max(0, o.y + o.vy * dt));
  }
}
export function noise() { // 128 x 128 heights, 5 octaves: one terrain chunk generated while playing
  const h = (x, y) => { let n = Math.imul(x, 374761393) + Math.imul(y, 668265263); n = Math.imul(n ^ (n >>> 13), 1274126177); return ((n ^ (n >>> 16)) >>> 0) / 4294967295; };
  const out = new Float32Array(128 * 128);
  for (let y = 0; y < 128; y++) for (let x = 0; x < 128; x++) {
    let v = 0, amp = 0.5, f = 0.03;
    for (let o = 0; o < 5; o++) { const px = x * f, py = y * f, ix = Math.floor(px), iy = Math.floor(py), fx = px - ix, fy = py - iy, ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy);
      const a = h(ix, iy), b = h(ix + 1, iy), c = h(ix, iy + 1), d = h(ix + 1, iy + 1); v += amp * (a + (b - a) * ux + (c - a) * uy + (a - b - c + d) * ux * uy); amp *= 0.5; f *= 2; }
    out[y * 128 + x] = v;
  }
  return out;
}
