// Everything that is so at one moment of the game, as the host has decided it, and how it becomes a message.
export type Stage = "shore" | "night" | "dawn" | "won" | "dark";
const stages: readonly Stage[] = ["shore", "night", "dawn", "won", "dark"];
/** What is on the shoulders: nothing, driftwood, a barrel alone, or a barrel together. */
export type Load = 0 | 1 | 2 | 3;
export interface Keeper {
  x: number; z: number; yaw: number; /** Metres a second. */ pace: number; /** Seconds since the staff was raised, or -1. */ swing: number;
  /** Seconds until one can move again, and until the sea gives one back. */ stun: number; sea: number;
  load: Load; /** Number of the last input that is in this, for who sent it. */ seq: number; /** Moved by the computer. */ bot: boolean; /** Has taken a gift this morning. */ given: boolean;
  fed: number; felled: number;
}
export type FoeKind = 0 | 1 | 2;
export const CRAB = 0, SHADE = 1, OLD = 2;
export interface Foe { id: number; kind: FoeKind; x: number; z: number; yaw: number; health: number; /** 0 walks, 1 eats, 2 raises its claws, 3 strikes, 4 flees, 5 is thrown. */ act: number; time: number }
export interface Cargo { id: number; barrel: boolean; x: number; z: number; /** Bits: 1 the first keeper has it, 2 the second. */ by: number }
export interface State {
  tick: number; stage: Stage; since: number; night: number; fuel: number;
  /** Of this night: 0 is still out, 1 came home, 2 was lost. */ ships: number[]; /** Of all nights. */ home: number;
  gifts: [boots: number, staff: number, wick: number]; /** Seconds since the bell of the wave rang, or -1; and where from. */ wave: number; side: number;
  keepers: [Keeper, Keeper]; cargo: Cargo[]; foes: Foe[];
}
export const NIGHTS = [80, 90, 105] as const, SHIPS = [0.36, 0.66, 0.95] as const, BRIGHT = 35, WARNING = 3.2, WASH = 1.3;

const newKeeper = (n: number): Keeper => ({ x: -4.2 + n, z: -0.4 + n * 1.3, yaw: 0.6, pace: 0, swing: -1, stun: 0, sea: 0, load: 0, seq: 0, bot: false, given: false, fed: 0, felled: 0 });
export const newState = (): State => ({ tick: 0, stage: "shore", since: 0, night: 0, fuel: 60, ships: [0, 0, 0], home: 0, gifts: [0, 0, 0], wave: -1, side: 0, keepers: [newKeeper(0), newKeeper(1)], cargo: [], foes: [] });

// One walk over all fields both writes and reads them, so the two sides cannot disagree about the order. Numbers travel in 16 bits.
type Carry = (value: number, scale: number) => number;
function carry(s: State, io: Carry): void {
  const list = <T>(all: T[], make: () => T, each: (v: T) => void) => { const n = io(all.length, 1); while (all.length < n) all.push(make()); all.length = n; all.forEach(each); };
  const long = (v: number) => { const low = io(v & 0x7fff, 1); return io(v >> 15, 1) * 0x8000 + low; };
  s.tick = long(s.tick);
  s.stage = stages[io(stages.indexOf(s.stage), 1)]!; s.since = io(Math.min(s.since, 300), 100); s.night = io(s.night, 1); s.fuel = io(s.fuel, 100); s.home = io(s.home, 1);
  for (let i = 0; i < 3; i++) { s.ships[i] = io(s.ships[i]!, 1); s.gifts[i] = io(s.gifts[i]!, 1); }
  s.wave = io(s.wave, 1000); s.side = io(s.side, 1000);
  for (const k of s.keepers) {
    k.x = io(k.x, 500); k.z = io(k.z, 500); k.yaw = io(k.yaw, 5000); k.pace = io(k.pace, 1000); k.swing = io(k.swing, 10000); k.stun = io(k.stun, 1000); k.sea = io(k.sea, 1000);
    k.load = io(k.load, 1) as Load; k.seq = long(k.seq); k.fed = io(k.fed, 1); k.felled = io(k.felled, 1);
    const bits = io(Number(k.bot) | Number(k.given) << 1, 1); k.bot = (bits & 1) > 0; k.given = (bits & 2) > 0;
  }
  list(s.cargo, () => ({ id: 0, barrel: false, x: 0, z: 0, by: 0 }), (c) => { c.id = io(c.id, 1); c.x = io(c.x, 500); c.z = io(c.z, 500); const bits = io(c.by | Number(c.barrel) << 2, 1); c.by = bits & 3; c.barrel = bits > 3; });
  list(s.foes, () => ({ id: 0, kind: 0, x: 0, z: 0, yaw: 0, health: 1, act: 0, time: 0 }), (f) => {
    f.id = io(f.id, 1); f.x = io(f.x, 500); f.z = io(f.z, 500); f.yaw = io(f.yaw, 5000); f.health = io(f.health, 1); f.time = io(Math.min(f.time, 30), 1000);
    const bits = io(f.kind | f.act << 2, 1); f.kind = (bits & 3) as FoeKind; f.act = bits >> 2;
  });
}
export function pack(s: State): Int16Array {
  const out: number[] = [];
  carry(s, (v, scale) => { const n = Math.round(v * scale); if (n < -32768 || n > 32767) throw new RangeError(`${v} does not fit into the message`); out.push(n); return v; });
  return Int16Array.from(out);
}
export function unpack(numbers: Int16Array): State {
  const s = newState(); let at = 0;
  carry(s, (_, scale) => { if (at >= numbers.length) throw new RangeError("the message is too short"); return numbers[at++]! / scale; });
  return s;
}
export const copy = (s: State): State => ({ ...s, ships: [...s.ships], gifts: [...s.gifts], keepers: [{ ...s.keepers[0] }, { ...s.keepers[1] }], cargo: s.cargo.map((c) => ({ ...c })), foes: s.foes.map((f) => ({ ...f })) });
