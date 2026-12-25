import { ext } from "@haniya/engine";
import { layerCount, layerIndex } from "./settings";
const none = new BigUint64Array(0), anyLayer = new Uint8Array(0);
function layersOf(ask) {
  if (!ask?.layers) return anyLayer;
  const wanted = new Uint8Array(layerCount());
  for (const name of ask.layers) wanted[layerIndex(name)] = 1;
  return wanted;
}
const exceptOf = (ask) => ask?.except === void 0 ? none : typeof ask.except === "bigint" ? BigUint64Array.of(ask.except) : BigUint64Array.from(ask.except);
const flagsOf = (ask, all) => (ask?.sensors ? 1 : 0) | (all ? 2 : 0) | (ask?.still ? 4 : 0);
function rows(numbers) {
  if (!numbers.length) return [];
  const entities = ext.physics2d_hits(), out = [];
  for (let i = 0; i < numbers.length / 6; ++i) {
    const n = numbers.subarray(i * 6, i * 6 + 6);
    out.push({ entity: entities[i * 2], part: entities[i * 2 + 1], distance: n[1], point: [n[2], n[3]], normal: [n[4], n[5]] });
  }
  return out;
}
function unit(direction) {
  const length = Math.hypot(...direction);
  if (!(length > 0)) throw new RangeError("the direction of a ray is [0, 0]");
  return [direction[0] / length, direction[1] / length];
}
const told = (shape) => "circle" in shape ? ["circle", [shape.circle * 2, shape.circle * 2], 0] : "box" in shape ? ["box", shape.box, shape.turn ?? 0] : ["capsule", shape.capsule, shape.turn ?? 0];
const raycast = (from, direction, distance = 1e3, ask) => rows(ext.physics2d_cast(Float32Array.of(...from, ...unit(direction), distance), layersOf(ask), exceptOf(ask), flagsOf(ask, false)))[0] ?? null;
const raycastAll = (from, direction, distance = 1e3, ask) => rows(ext.physics2d_cast(Float32Array.of(...from, ...unit(direction), distance), layersOf(ask), exceptOf(ask), flagsOf(ask, true)));
function raycasts(rays, ask) {
  const numbers = ext.physics2d_cast(rays, layersOf(ask), exceptOf(ask), flagsOf(ask, false)), out = new Array(Math.floor(rays.length / 5)).fill(null);
  rows(numbers).forEach((hit, i) => {
    out[numbers[i * 6]] = hit;
  });
  return out;
}
const moving = (shape, at, direction, distance, ask, all) => {
  const [kind, size, turn] = told(shape);
  return rows(ext.physics2d_sweep(kind, Float32Array.of(...size, turn, ...at, ...unit(direction), distance), layersOf(ask), exceptOf(ask), flagsOf(ask, all)));
};
const sweep = (shape, at, direction, distance, ask) => moving(shape, at, direction, distance, ask, false)[0] ?? null;
const sweepAll = (shape, at, direction, distance, ask) => moving(shape, at, direction, distance, ask, true);
function overlap(shape, at, ask) {
  const [kind, size, turn] = told(shape);
  return rows(ext.physics2d_overlap(kind, Float32Array.of(...size, turn, ...at), layersOf(ask), exceptOf(ask), flagsOf(ask, true)));
}
const contacts = (entity) => rows(ext.physics2d_contacts(entity, 0));
function penetrations(deeper) {
  const numbers = ext.physics2d_contacts(null, deeper), found = rows(numbers), bodies = found.length ? ext.physics2d_askers() : none;
  return found.map((hit, i) => ({ body: bodies[numbers[i * 6]], ...hit }));
}
function slide(size, at, way, ask) {
  const n = ext.physics2d_slide(Float32Array.of(...size, ...at, ...way), layersOf(ask), exceptOf(ask), flagsOf(ask, true), Math.cos(ask?.slope ?? 0.87));
  const all = ext.physics2d_hits(), grounded = n[2] === 1, touches = [];
  for (let i = grounded ? 2 : 0; i < all.length; i += 2) if (!touches.includes(all[i])) touches.push(all[i]);
  return { position: [n[0], n[1]], ground: grounded ? all[0] : null, normal: grounded ? [n[3], n[4]] : null, touches };
}
export {
  contacts,
  overlap,
  penetrations,
  raycast,
  raycastAll,
  raycasts,
  slide,
  sweep,
  sweepAll
};
