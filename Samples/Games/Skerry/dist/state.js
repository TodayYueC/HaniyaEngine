const stages = ["shore", "night", "dawn", "won", "dark"];
const CRAB = 0, SHADE = 1, OLD = 2;
const NIGHTS = [80, 90, 105], SHIPS = [0.36, 0.66, 0.95], BRIGHT = 35, WARNING = 3.2, WASH = 1.3;
const newKeeper = (n) => ({ x: -4.2 + n, z: -0.4 + n * 1.3, yaw: 0.6, pace: 0, swing: -1, stun: 0, sea: 0, load: 0, seq: 0, bot: false, given: false, fed: 0, felled: 0 });
const newState = () => ({ tick: 0, stage: "shore", since: 0, night: 0, fuel: 60, ships: [0, 0, 0], home: 0, gifts: [0, 0, 0], wave: -1, side: 0, keepers: [newKeeper(0), newKeeper(1)], cargo: [], foes: [] });
function carry(s, io) {
  const list = (all, make, each) => {
    const n = io(all.length, 1);
    while (all.length < n) all.push(make());
    all.length = n;
    all.forEach(each);
  };
  const long = (v) => {
    const low = io(v & 32767, 1);
    return io(v >> 15, 1) * 32768 + low;
  };
  s.tick = long(s.tick);
  s.stage = stages[io(stages.indexOf(s.stage), 1)];
  s.since = io(Math.min(s.since, 300), 100);
  s.night = io(s.night, 1);
  s.fuel = io(s.fuel, 100);
  s.home = io(s.home, 1);
  for (let i = 0; i < 3; i++) {
    s.ships[i] = io(s.ships[i], 1);
    s.gifts[i] = io(s.gifts[i], 1);
  }
  s.wave = io(s.wave, 1e3);
  s.side = io(s.side, 1e3);
  for (const k of s.keepers) {
    k.x = io(k.x, 500);
    k.z = io(k.z, 500);
    k.yaw = io(k.yaw, 5e3);
    k.pace = io(k.pace, 1e3);
    k.swing = io(k.swing, 1e4);
    k.stun = io(k.stun, 1e3);
    k.sea = io(k.sea, 1e3);
    k.load = io(k.load, 1);
    k.seq = long(k.seq);
    k.fed = io(k.fed, 1);
    k.felled = io(k.felled, 1);
    const bits = io(Number(k.bot) | Number(k.given) << 1, 1);
    k.bot = (bits & 1) > 0;
    k.given = (bits & 2) > 0;
  }
  list(s.cargo, () => ({ id: 0, barrel: false, x: 0, z: 0, by: 0 }), (c) => {
    c.id = io(c.id, 1);
    c.x = io(c.x, 500);
    c.z = io(c.z, 500);
    const bits = io(c.by | Number(c.barrel) << 2, 1);
    c.by = bits & 3;
    c.barrel = bits > 3;
  });
  list(s.foes, () => ({ id: 0, kind: 0, x: 0, z: 0, yaw: 0, health: 1, act: 0, time: 0 }), (f) => {
    f.id = io(f.id, 1);
    f.x = io(f.x, 500);
    f.z = io(f.z, 500);
    f.yaw = io(f.yaw, 5e3);
    f.health = io(f.health, 1);
    f.time = io(Math.min(f.time, 30), 1e3);
    const bits = io(f.kind | f.act << 2, 1);
    f.kind = bits & 3;
    f.act = bits >> 2;
  });
}
function pack(s) {
  const out = [];
  carry(s, (v, scale) => {
    const n = Math.round(v * scale);
    if (n < -32768 || n > 32767) throw new RangeError(`${v} does not fit into the message`);
    out.push(n);
    return v;
  });
  return Int16Array.from(out);
}
function unpack(numbers) {
  const s = newState();
  let at = 0;
  carry(s, (_, scale) => {
    if (at >= numbers.length) throw new RangeError("the message is too short");
    return numbers[at++] / scale;
  });
  return s;
}
const copy = (s) => ({ ...s, ships: [...s.ships], gifts: [...s.gifts], keepers: [{ ...s.keepers[0] }, { ...s.keepers[1] }], cargo: s.cargo.map((c) => ({ ...c })), foes: s.foes.map((f) => ({ ...f })) });
export {
  BRIGHT,
  CRAB,
  NIGHTS,
  OLD,
  SHADE,
  SHIPS,
  WARNING,
  WASH,
  copy,
  newState,
  pack,
  unpack
};
