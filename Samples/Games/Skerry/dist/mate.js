import { ahead } from "./foes";
import { BELL, DOOR, far, GIFTS, SOLID, turnTo, washed } from "./isle";
import { still } from "./keeper";
import { OLD, SHADE } from "./state";
const go = (from, to, near = 0.25) => {
  const d = far(from, to);
  if (d < near) return { x: 0, z: 0 };
  let x = (to.x - from.x) / d, z = (to.z - from.z) / d;
  for (const s of SOLID) {
    const ax = s.x - from.x, az = s.z - from.z, along = ax * x + az * z, side = ax * z - az * x, room = s.r + 0.6;
    if (along < 0 || along > d + s.r * 0.5 || along > 4 + s.r || Math.abs(side) > room || far(s, to) < s.r) continue;
    const k = side > 0 ? 1 : -1, away = Math.max(0.35, (room - Math.abs(side)) / Math.max(0.6, along - s.r * 0.6)), nx = x - z * k * away, nz = z + x * k * away, l = Math.hypot(nx, nz);
    x = nx / l;
    z = nz / l;
  }
  return { x, z };
};
function think(s, n, seq, eager = false) {
  const out = plan(s, n, seq, eager);
  if (eager || s.wave >= 0) return out;
  if (s.tick % 300 < 80) return still(seq, s.tick);
  out.x *= 0.85;
  out.z *= 0.85;
  return out;
}
function plan(s, n, seq, eager) {
  const me = s.keepers[n], other = s.keepers[1 - n], out = still(seq, s.tick), to = (p, near) => Object.assign(out, go(me, p, near)), tap = s.tick % 8 === 0;
  const use = (p, near) => {
    if (far(me, p) < near) out.use = tap;
    else to(p);
    return out;
  };
  if (me.sea > 0 || me.stun > 0) return out;
  if (s.stage === "shore" || s.stage === "won") return eager && s.since > 2 ? use(BELL, 1.4) : to({ x: BELL.x + 2 + n, z: BELL.z + 1.6 }, 0.6);
  if (s.stage === "dawn") return me.given ? to({ x: 1.5 + n * 1.4, z: 2.4 }, 0.5) : use(GIFTS[(s.night + n) % 3], 1);
  if (s.stage === "dark") return out;
  if (s.wave >= 0 && washed(me.x, me.z, s.side) && s.wave < 4.4) return to({ x: DOOR.x - Math.cos(s.side), z: 0.8 });
  const foe = pick(s, n);
  if (me.load === 0 && foe) return fight(s, n, foe, out, to);
  if (me.load === 1 || me.load === 3) return to(DOOR);
  if (me.load === 2) return far(me, other) < 11 || other.load === 0 ? to(DOOR) : to(DOOR);
  const barrel = s.cargo.find((c) => c.barrel), lone = (at) => s.wave < 0 || !washed(at.x, at.z, s.side);
  if (barrel && lone(barrel) && other.load !== 1 && (barrel.by || (n === 0 ? other.bot || eager : true) && far(other, barrel) < 9 && s.fuel < 70)) return use(barrel, 1.3);
  const wood = s.cargo.filter((c) => !c.barrel && !c.by && lone(c)).sort((a, b) => cost(a) - cost(b))[0];
  function cost(c) {
    return far(me, c) + 0.6 * far(c, DOOR) + (other.load === 0 && far(other, c) < far(me, c) ? 5 : 0);
  }
  return wood ? use(wood, 1) : to({ x: DOOR.x + (n ? 1.8 : -1.8), z: 1.6 }, 0.6);
}
function pick(s, n) {
  const me = s.keepers[n], other = s.keepers[1 - n];
  return s.foes.filter((f) => f.act !== 5).map((f) => ({ f, d: f.kind === OLD ? far(f, me) * 0.8 : far(f, me) - (far(f, DOOR) < 2.5 ? 6 : 0) + (far(f, other) < far(f, me) && other.load === 0 ? 3 : 0) })).filter(({ f, d }) => d < (f.kind === OLD ? 6 : f.kind === SHADE ? 4 : 4.5)).sort((a, b) => a.d - b.d)[0]?.f;
}
function fight(s, n, f, out, to) {
  const me = s.keepers[n], d = far(me, f), face = Math.atan2(f.x - me.x, f.z - me.z);
  if (f.kind === OLD) {
    const behind = Math.abs(turnTo(f.yaw, Math.atan2(me.x - f.x, me.z - f.z))) > 1.95;
    if (!behind) {
      const a = Math.atan2(me.x - f.x, me.z - f.z), side = turnTo(f.yaw, a) >= 0 ? 1 : -1, r = f.act === 2 ? 4 : 2.9, p = { x: f.x + Math.sin(a + side * 0.7) * r, z: f.z + Math.cos(a + side * 0.7) * r };
      return to(p);
    }
    if (d > 2.2) return to(ahead(f, -1.6));
  } else if (d > 1.25) return to(f, 0.1);
  if (Math.abs(turnTo(me.yaw, face)) > 0.7) {
    out.x = Math.sin(face) * 0.4;
    out.z = Math.cos(face) * 0.4;
  } else out.hit = me.swing < 0;
  return out;
}
export {
  think
};
