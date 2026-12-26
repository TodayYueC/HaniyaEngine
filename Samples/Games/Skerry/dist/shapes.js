import { geometry, Quat, Vec3 } from "@haniya/engine";
const rgb = (hex) => {
  const n = parseInt(hex.slice(1), 16), part = (shift) => {
    const v = (n >> shift & 255) / 255;
    return v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4;
  };
  return [part(16), part(8), part(0)];
};
const mix = (a, b, t) => {
  const k = Math.min(1, Math.max(0, t));
  return [a[0] + (b[0] - a[0]) * k, a[1] + (b[1] - a[1]) * k, a[2] + (b[2] - a[2]) * k];
};
const hash = (x, y = 0, z = 0) => {
  let h = Math.imul(x | 0, 374761393) ^ Math.imul(y | 0, 668265263) ^ Math.imul(z | 0, 2147483629);
  h = Math.imul(h ^ h >>> 13, 1274126177);
  return ((h ^ h >>> 16) >>> 0) / 4294967296;
};
function noise(x, z, seed = 0) {
  const ix = Math.floor(x), iz = Math.floor(z), fx = x - ix, fz = z - iz, u = fx * fx * (3 - 2 * fx), v = fz * fz * (3 - 2 * fz);
  const low = hash(ix, iz, seed) * (1 - u) + hash(ix + 1, iz, seed) * u, high = hash(ix, iz + 1, seed) * (1 - u) + hash(ix + 1, iz + 1, seed) * u;
  return low * (1 - v) + high * v;
}
const layers = (x, z, seed = 0) => noise(x, z, seed) * 0.55 + noise(x * 2.1, z * 2.1, seed + 1) * 0.29 + noise(x * 4.3, z * 4.3, seed + 2) * 0.16;
function paint(mesh, color, glow = 0) {
  const count = mesh.positions.length / 3, colors = new Float32Array(count * 4), normals = mesh.normals ?? geometry.normals(mesh).normals;
  for (let i = 0; i < count; i++) {
    const c = typeof color === "function" ? color([...mesh.positions.subarray(i * 3, i * 3 + 3)], [...normals.subarray(i * 3, i * 3 + 3)]) : color;
    colors.set([c[0], c[1], c[2], 1 - glow], i * 4);
  }
  return { ...mesh, colors };
}
function round(mesh) {
  const out = geometry.normals(mesh), n = out.normals, sums = /* @__PURE__ */ new Map(), key = (i) => [0, 1, 2].map((k) => Math.round(mesh.positions[i + k] * 2e3)).join();
  for (let i = 0; i < n.length; i += 3) {
    const s = sums.get(key(i)) ?? [0, 0, 0];
    sums.set(key(i), [s[0] + n[i], s[1] + n[i + 1], s[2] + n[i + 2]]);
  }
  for (let i = 0; i < n.length; i += 3) {
    const s = sums.get(key(i));
    if (Math.hypot(...s) > 0.01) n.set(Vec3.normalize(s), i);
  }
  return out;
}
function dent(mesh, amount, seed = 0, size = 1) {
  const positions = mesh.positions.slice();
  for (let i = 0; i < positions.length; i += 3) {
    const at = [0, 1, 2].map((k) => Math.round(positions[i + k] * 50 / size));
    for (let k = 0; k < 3; k++) positions[i + k] += (hash(at[0] + k * 71, at[1], at[2] + seed * 13) - 0.5) * 2 * amount;
  }
  return round({ positions, indices: mesh.indices, ...mesh.uvs && { uvs: mesh.uvs } });
}
function facets(mesh) {
  const n = mesh.indices.length, positions = new Float32Array(n * 3), indices = new Uint32Array(n);
  for (let i = 0; i < n; i++) {
    positions.set(mesh.positions.subarray(mesh.indices[i] * 3, mesh.indices[i] * 3 + 3), i * 3);
    indices[i] = i;
  }
  return geometry.normals({ positions, indices });
}
const put = (mesh, position, rotation, scale) => keep(mesh, { position: [...position], ...rotation && { rotation: Quat.fromEuler(...rotation) }, ...scale !== void 0 && { scale: typeof scale === "number" ? [scale, scale, scale] : [...scale] } });
function between(mesh, from, to) {
  const way = Vec3.sub(to, from);
  return keep(mesh, { position: Vec3.lerp(from, to, 0.5), rotation: Quat.fromTo([0, 1, 0], way), scale: [1, Vec3.length(way), 1] });
}
const keep = (mesh, by) => {
  const out = geometry.transform(mesh, by);
  return mesh.colors && !out.colors ? { ...out, colors: mesh.colors } : out;
};
const join = (...meshes) => geometry.merge(meshes);
const box = (width, height, depth) => geometry.box({ width, height, depth });
const limb = (below, above, segments = 7) => geometry.cylinder({ radiusBottom: below, radiusTop: above, height: 1, segments });
const ball = (radius, detail = 8) => geometry.sphere({ radius, rings: Math.max(4, Math.round(detail * 0.75)), segments: detail });
function stone(width, height, depth, seed, worn = 0.07, n = 3) {
  const cube = box(1, 1, 1), positions = [], indices = [];
  for (let side = 0; side < 6; side++) {
    const c = [0, 1, 2, 3].map((k) => cube.positions.subarray((side * 4 + k) * 3, (side * 4 + k) * 3 + 3)), first = positions.length / 3;
    const middle = [0, 1, 2].map((k) => (c[0][k] + c[1][k] + c[2][k] + c[3][k]) / 4), a = [0, 1, 2].map((k) => c[1][k] - c[0][k]);
    const out = middle.map((v) => v * 2), b = [out[1] * a[2] - out[2] * a[1], out[2] * a[0] - out[0] * a[2], out[0] * a[1] - out[1] * a[0]];
    for (let j = 0; j <= n; j++) for (let i = 0; i <= n; i++) {
      const u = i / n - 0.5, v = j / n - 0.5, p = [0, 1, 2].map((k) => middle[k] + a[k] * u + b[k] * v);
      const edge = p.filter((q) => Math.abs(q) > 0.49).length - 1;
      positions.push(...p.map((q, k) => q * [width, height, depth][k] * (1 - 0.05 * Math.max(0, edge))));
    }
    for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) {
      const o = first + j * (n + 1) + i;
      indices.push(o, o + 1, o + n + 1, o + 1, o + n + 2, o + n + 1);
    }
  }
  return facets(dent({ positions: Float32Array.from(positions), indices: Uint32Array.from(indices) }, worn * Math.min(width, height, depth), seed));
}
function boulder(radius, seed) {
  return facets(dent(geometry.transform(ball(radius, 9), { scale: [1, 0.72 + hash(seed) * 0.25, 0.85 + hash(seed, 1) * 0.3] }), radius * 0.13, seed));
}
function turned(points, segments = 10) {
  const positions = [], indices = [], n = segments + 1;
  for (const [r, y] of points) for (let i = 0; i <= segments; i++) {
    const a = i / segments * Math.PI * 2;
    positions.push(Math.sin(a) * r, y, Math.cos(a) * r);
  }
  for (let j = 0; j + 1 < points.length; j++) for (let i = 0; i < segments; i++) {
    const a = j * n + i;
    indices.push(a, a + 1, a + n, a + 1, a + n + 1, a + n);
  }
  return round({ positions: Float32Array.from(positions), indices: Uint32Array.from(indices) });
}
export {
  ball,
  between,
  boulder,
  box,
  dent,
  facets,
  hash,
  join,
  layers,
  limb,
  mix,
  noise,
  paint,
  put,
  rgb,
  round,
  stone,
  turned
};
