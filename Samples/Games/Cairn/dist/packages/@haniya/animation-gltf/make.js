import { Quat, Vec3 } from "@haniya/engine";
const parentsOf = (joints) => joints.map(({ parent }, i) => {
  if (parent === void 0 || parent === null) return -1;
  const at = typeof parent === "number" ? parent : joints.findIndex((j) => j.name === parent);
  if (at < 0 || at >= i) throw new RangeError(`${joints[i].name}: its parent ${parent} must be a joint before it`);
  return at;
});
function placesOf(joints) {
  const parents = parentsOf(joints), places = [], turns = [], sizes = [];
  joints.forEach((j, i) => {
    const up = parents[i], at = j.position ?? [0, 0, 0], turn = j.rotation ?? [0, 0, 0, 1], size = j.scale ?? [1, 1, 1];
    places.push(up < 0 ? [...at] : Vec3.add(places[up], Quat.rotate(turns[up], Vec3.mul(at, sizes[up]))));
    turns.push(up < 0 ? [...turn] : Quat.multiply(turns[up], turn)), sizes.push(up < 0 ? [...size] : Vec3.mul(sizes[up], size));
  });
  return places;
}
function weightsFor(positions, joints, options = {}) {
  const places = placesOf(joints), parents = parentsOf(joints), power = 2 / Math.max(options.soft ?? 0.35, 0.05);
  const bones = [];
  const add = (joint, to) => {
    const way = Vec3.sub(to, places[joint]);
    bones.push({ joint, from: places[joint], way, square: Vec3.dot(way, way) });
  };
  joints.forEach((j, i) => {
    if (options.ignore?.includes(j.name)) return;
    const below = parents.flatMap((up, k) => up === i ? [k] : []);
    for (const k of below) add(i, places[k]);
    const tip = options.tips?.[j.name];
    if (tip) add(i, Vec3.add(places[i], tip));
    else if (!below.length) add(i, places[i]);
  });
  if (!bones.length) throw new RangeError("a skeleton needs at least one joint");
  const count = positions.length / 3, own = new Uint16Array(count * 4), weights = new Float32Array(count * 4);
  const best = new Float64Array(joints.length);
  for (let v = 0; v < count; ++v) {
    best.fill(Infinity);
    const x = positions[v * 3], y = positions[v * 3 + 1], z = positions[v * 3 + 2];
    for (const { joint, from, way, square } of bones) {
      const px = x - from[0], py = y - from[1], pz = z - from[2];
      const t = square > 0 ? Math.min(1, Math.max(0, (px * way[0] + py * way[1] + pz * way[2]) / square)) : 0;
      const dx = px - way[0] * t, dy = py - way[1] * t, dz = pz - way[2] * t;
      best[joint] = Math.min(best[joint], Math.sqrt(dx * dx + dy * dy + dz * dz));
    }
    const near = [...best.keys()].filter((j) => best[j] < Infinity).sort((a, b) => best[a] - best[b] || a - b).slice(0, 4), least = Math.max(best[near[0]], 1e-5);
    near.forEach((j, k) => {
      const share = Math.pow(least / Math.max(best[j], 1e-5), power);
      own[v * 4 + k] = j, weights[v * 4 + k] = share < 0.02 ? 0 : share;
    });
    const sum = weights[v * 4] + weights[v * 4 + 1] + weights[v * 4 + 2] + weights[v * 4 + 3];
    for (let k = 0; k < 4; ++k) weights[v * 4 + k] /= sum;
  }
  return { joints: own, weights };
}
function clipFrom(name, seconds, joints, pose, options = {}) {
  const steps = Math.max(1, Math.round(seconds * (options.rate ?? 30))), times = Float32Array.from({ length: steps + 1 }, (_, i) => i / steps * seconds);
  const tracks = /* @__PURE__ */ new Map();
  times.forEach((time, i) => {
    for (const [called, what] of Object.entries(pose(time))) {
      const put = (property, rest, value) => {
        const key = `${called}/${property}`;
        let track = tracks.get(key);
        if (!track) {
          track = { ...property ? { joint: called, property } : { morph: called }, width: rest.length, rest, values: new Float32Array((steps + 1) * rest.length) };
          for (let k = 0; k <= steps; ++k) track.values.set(rest, k * rest.length);
          tracks.set(key, track);
        }
        track.values.set(value, i * track.width);
      };
      if (typeof what === "number") {
        put(void 0, [0], [what]);
        continue;
      }
      const joint = joints.find((j) => j.name === called);
      if (!joint) throw new RangeError(`${name}: there is no joint ${called}`);
      const turn = joint.rotation ?? [0, 0, 0, 1];
      if (what.position) put("position", joint.position ?? [0, 0, 0], what.position);
      if (what.rotation ?? what.turn) put("rotation", turn, Quat.normalize(what.rotation ?? Quat.multiply(turn, what.turn)));
      if (what.scale) put("scale", joint.scale ?? [1, 1, 1], what.scale);
    }
  });
  return { name, seconds, tracks: [...tracks.values()].map(({ joint, morph, property, values }) => ({ ...morph === void 0 ? { joint, property } : { morph }, times, values })) };
}
export {
  clipFrom,
  placesOf,
  weightsFor
};
