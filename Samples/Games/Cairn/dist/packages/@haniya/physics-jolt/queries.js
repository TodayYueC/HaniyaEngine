import { ext } from "@haniya/engine";
import { layerIndex, layerCount } from "./settings";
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
  const entities = ext.physics_hits(), out = [];
  for (let i = 0; i < numbers.length / 8; ++i) {
    const n = numbers.subarray(i * 8, i * 8 + 8);
    out.push({ entity: entities[i * 2], part: entities[i * 2 + 1], distance: n[1], point: [n[2], n[3], n[4]], normal: [n[5], n[6], n[7]] });
  }
  return out;
}
function ray(from, direction, distance) {
  const length = Math.hypot(...direction);
  if (!(length > 0)) throw new RangeError("the direction of a ray is [0, 0, 0]");
  return [...from, direction[0] / length, direction[1] / length, direction[2] / length, distance];
}
function told(shape) {
  const turn = "turn" in shape && shape.turn || [0, 0, 0, 1];
  if ("box" in shape) return ["box", shape.box, turn];
  if ("sphere" in shape) return ["sphere", [shape.sphere * 2, shape.sphere * 2, shape.sphere * 2], turn];
  const [kind, [radius, height]] = "capsule" in shape ? ["capsule", shape.capsule] : ["cylinder", shape.cylinder];
  return [kind, [radius * 2, height, radius * 2], turn];
}
const raycast = (from, direction, distance = 1e3, ask) => rows(ext.physics_cast(Float32Array.from(ray(from, direction, distance)), layersOf(ask), exceptOf(ask), flagsOf(ask, false)))[0] ?? null;
const raycastAll = (from, direction, distance = 1e3, ask) => rows(ext.physics_cast(Float32Array.from(ray(from, direction, distance)), layersOf(ask), exceptOf(ask), flagsOf(ask, true)));
function raycasts(rays, ask) {
  const numbers = ext.physics_cast(rays, layersOf(ask), exceptOf(ask), flagsOf(ask, false)), out = new Array(Math.floor(rays.length / 7)).fill(null);
  rows(numbers).forEach((hit, i) => {
    out[numbers[i * 8]] = hit;
  });
  return out;
}
const moving = (shape, at, direction, distance, ask, all) => {
  const [kind, size, turn] = told(shape), [, , , x, y, z] = ray(at, direction, distance);
  return rows(ext.physics_sweep(kind, Float32Array.of(...size, ...at, ...turn, x, y, z, distance), layersOf(ask), exceptOf(ask), flagsOf(ask, all)));
};
const sweep = (shape, at, direction, distance, ask) => moving(shape, at, direction, distance, ask, false)[0] ?? null;
const sweepAll = (shape, at, direction, distance, ask) => moving(shape, at, direction, distance, ask, true);
function overlap(shape, at, ask) {
  const [kind, size, turn] = told(shape);
  return rows(ext.physics_overlap(kind, Float32Array.of(...size, ...at, ...turn), layersOf(ask), exceptOf(ask), flagsOf(ask, true)));
}
const contacts = (entity) => rows(ext.physics_contacts(entity, 0));
function penetrations(deeper = 0.03) {
  const numbers = ext.physics_contacts(null, deeper), found = rows(numbers), bodies = found.length ? ext.physics_askers() : none;
  return found.map((hit, i) => ({ body: bodies[numbers[i * 8]], ...hit }));
}
export {
  contacts,
  overlap,
  penetrations,
  raycast,
  raycastAll,
  raycasts,
  sweep,
  sweepAll
};
