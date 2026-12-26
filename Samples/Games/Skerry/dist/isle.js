const WIDE = 15, DEEP = 10;
const LAMP = { x: 0, z: -3.2, r: 2.3 }, DOOR = { x: 0, z: -0.3 }, BELL = { x: -5.6, z: 1.2 }, HOME = [{ x: -4.2, z: -0.4 }, { x: -3.2, z: 0.9 }];
const HUT = { x: -7.6, z: -2.6, r: 2 };
const GIFTS = [{ x: 3.4, z: 1.2 }, { x: 5, z: 0.4 }, { x: 6.4, z: -0.8 }];
const SOLID = [LAMP, HUT, { x: 9.6, z: -3.4, r: 1.5 }, { x: 7.4, z: 4.4, r: 1 }, { x: -10.6, z: 2.6, r: 1.1 }, { x: -2.4, z: 6, r: 0.9 }, { ...BELL, r: 0.3 }];
function inland(x, z) {
  const a = Math.atan2(z / DEEP, x / WIDE);
  return 1 - Math.hypot(x / WIDE, z / DEEP) / (1 + 0.07 * Math.sin(3 * a + 1) + 0.05 * Math.sin(5 * a + 2.2) + 0.03 * Math.sin(9 * a));
}
const smooth = (from, to, v) => {
  const t = Math.min(1, Math.max(0, (v - from) / (to - from)));
  return t * t * (3 - 2 * t);
};
function height(x, z) {
  const d = inland(x, z);
  return -1.6 + 1.85 * smooth(-0.16, 0.05, d) + 0.35 * smooth(0.05, 0.3, d) + 0.5 * smooth(0.42, 0.7, d);
}
const SHORE = 0.045;
function shore(angle, inside = SHORE) {
  let low = 0, high = 30;
  for (let i = 0; i < 24; i++) {
    const r = (low + high) / 2;
    if (inland(Math.cos(angle) * r, Math.sin(angle) * r) > inside) low = r;
    else high = r;
  }
  return { x: Math.cos(angle) * low, z: Math.sin(angle) * low };
}
const washed = (x, z, side) => x / WIDE * Math.cos(side) + z / DEEP * Math.sin(side) > 0.36 && Math.hypot(x - DOOR.x, z - DOOR.z) > 2.4;
const far = (a, b) => Math.hypot(a.x - b.x, a.z - b.z);
const turnTo = (from, to) => Math.atan2(Math.sin(to - from), Math.cos(to - from));
function move(p, dx, dz, radius, swims = false) {
  const free = (x, z) => swims || inland(x, z) > SHORE;
  if (free(p.x + dx, p.z + dz)) {
    p.x += dx;
    p.z += dz;
  } else if (free(p.x + dx, p.z)) p.x += dx;
  else if (free(p.x, p.z + dz)) p.z += dz;
  for (const s of SOLID) {
    const x = p.x - s.x, z = p.z - s.z, d = Math.hypot(x, z), least = s.r + radius;
    if (d < least && d > 1e-6) {
      p.x = s.x + x / d * least;
      p.z = s.z + z / d * least;
    }
  }
}
export {
  BELL,
  DEEP,
  DOOR,
  GIFTS,
  HOME,
  HUT,
  LAMP,
  SHORE,
  SOLID,
  WIDE,
  far,
  height,
  inland,
  move,
  shore,
  turnTo,
  washed
};
