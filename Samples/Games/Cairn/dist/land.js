import { defineAsset, gen, geometry, Quat } from "@haniya/engine";
import { Collider } from "./packages/@haniya/physics-jolt/index.js";
import { Block, Ground } from "./packages/@haniya/navigation-recast/index.js";
import { looks } from "./looks";
import { HARD, meadow, props } from "./props";
import { hash } from "./shapes";
function groundMesh(half, cells, height, color) {
  const n = cells + 1, size = half * 2 / cells, positions = new Float32Array(n * n * 3), colors = new Float32Array(n * n * 4), indices = new Uint32Array(cells * cells * 6), at = (i) => i * size - half;
  for (let j = 0, v = 0; j < n; j++) for (let i = 0; i < n; i++, v++) positions.set([at(i), height(at(i), at(j)), at(j)], v * 3);
  for (let j = 0, v = 0; j < n; j++) for (let i = 0; i < n; i++, v++) {
    const y = (a, b) => positions[(Math.min(cells, Math.max(0, b)) * n + Math.min(cells, Math.max(0, a))) * 3 + 1];
    colors.set([...color(at(i), y(i, j), at(j), Math.hypot(y(i + 1, j) - y(i - 1, j), y(i, j + 1) - y(i, j - 1)) / (2 * size)), 1], v * 4);
  }
  for (let j = 0, k = 0; j < cells; j++) for (let i = 0; i < cells; i++, k += 6) {
    const a = j * n + i, b = a + 1, c = a + n, d = c + 1, y = (v) => positions[v * 3 + 1];
    indices.set(Math.abs(y(a) - y(d)) < Math.abs(y(b) - y(c)) ? [a, d, b, a, c, d] : [a, c, b, b, c, d], k);
  }
  return geometry.normals({ positions, colors, indices });
}
const WALLS = /* @__PURE__ */ new Set(["wall", "broken", "cliff", "arch"]);
class Stage {
  constructor(root, height, look) {
    this.root = root;
    this.height = height;
    this.look = look;
  }
  set(prop, x, z, o = {}) {
    const { scale = 1, turn = 0, tilt = [0, 0], sink = 0 } = o, size = typeof scale === "number" ? scale : Math.max(scale[0], scale[2]);
    const it = this.root.add(o.name ?? prop, { mesh: props[prop], material: looks[o.look ?? this.look], position: [x, (o.y ?? this.height(x, z)) - sink, z], rotation: Quat.fromEuler(tilt[0], turn, tilt[1]), scale });
    if (o.soft) return it;
    if (prop.startsWith("tree") || prop.startsWith("pine")) it.with(Collider, { shape: "cylinder", size: [0.6, 5, 0.6], center: [0, 2, 0], layer: "prop" }).with(Block, { kind: "cylinder", size: [0.7 * size, 3, 0.7 * size] });
    else if (HARD[prop]) it.with(Collider, { shape: HARD[prop], layer: WALLS.has(prop) ? "still" : "prop" }).with(Ground, { solid: true });
    return it;
  }
}
function addGround(root, name, o) {
  const model = defineAsset(`${name}.ground`, () => gen.mesh(groundMesh(o.half, o.cells, o.height, o.color)));
  root.add("ground", { mesh: model, material: looks.ground, castShadows: true }).with(Collider, { shape: "mesh", layer: "still", friction: 0.8 }).with(Ground);
  const { grass } = o;
  if (!grass) return;
  const piece = 20, group = root.add("grass"), count = Math.ceil(o.half * 2 / piece);
  for (let j = 0; j < count; j++) for (let i = 0; i < count; i++) {
    const places = [], x0 = i * piece - o.half, z0 = j * piece - o.half;
    for (let k = 0; k < grass.per; k++) {
      const x = x0 + hash(k, i * 131 + j, 1) * piece, z = z0 + hash(k, i * 131 + j, 2) * piece;
      if (hash(k, i * 131 + j, 3) < grass.grows(x, z)) places.push([x - x0, o.height(x, z), z - z0]);
    }
    if (places.length < 20) continue;
    group.add(`${i}.${j}`, { mesh: defineAsset(`${name}.grass.${i}.${j}`, () => gen.mesh(meadow(places, i * 71 + j, grass.colors, grass.tall))), material: looks.grass, position: [x0, 0, z0], castShadows: false });
  }
}
const spot = (height, x, z, y = 0) => [x, height(x, z) + y, z];
export {
  Stage,
  addGround,
  groundMesh,
  spot
};
