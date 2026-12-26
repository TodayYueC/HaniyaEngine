// The rules of the nights. Only the host, or who plays alone, has this; everybody else sees its state.
import { SeededRng } from "@haniya/engine";
import { drowned, emerge, foesStep, strike } from "./foes";
import { BELL, DOOR, far, GIFTS, inland, shore, SOLID, washed, type Spot } from "./isle";
import { STRIKE, walk, type Input } from "./keeper";
import { BRIGHT, CRAB, newState, NIGHTS, OLD, SHADE, SHIPS, WARNING, WASH, type Cargo, type Foe, type Keeper, type Stage, type State } from "./state";

/** Something to hear and see once. */
export type Told = "swing" | "hit" | "gone" | "clank" | "pinch" | "chill" | "slam" | "take" | "drop" | "feed" | "gift" | "bell" | "warn" | "wave" | "swept" | "ship" | "horn" | "wreck" | "old" | "oldgone" | "night" | "dawn" | "won" | "dark";
export interface Event { what: Told; x: number; z: number }
interface Clocks { wood: number; barrel: number; crab: number; shade: number; wave: number; old: boolean }

export class Rules {
  state: State = newState();
  events: Event[] = [];
  readonly random: SeededRng;
  #ids = 0;
  #clocks: Clocks = { wood: 1, barrel: 12, crab: 9, shade: 14, wave: 40, old: false };
  /** Where the foes were in the last second, for who sees them later. */
  #past: { tick: number; foes: { id: number; x: number; z: number }[] }[] = [];

  constructor(seed: number, night = 0, gifts: State["gifts"] = [0, 0, 0], home = 0) { this.random = new SeededRng(seed); Object.assign(this.state, { night, gifts: [...gifts], home }); }
  next(): number { return (this.#ids = (this.#ids % 30000) + 1); }
  tell(what: Told, at: Spot = DOOR): void { this.events.push({ what, x: at.x, z: at.z }); }
  #go(stage: Stage): void { this.state.stage = stage; this.state.since = 0; }

  /** One step. Of each keeper all inputs that have come: usually one; none if they are late. */
  step(inputs: readonly [readonly Input[], readonly Input[]], dt: number): void {
    const s = this.state;
    s.tick++; s.since += dt;
    for (const n of [0, 1] as const) for (const input of inputs[n]) this.#keeper(n, input, dt);
    this.#carry();
    if (s.stage === "night") this.#night(dt);
    if (s.stage === "dawn" && s.since > 1 && (s.keepers.every((k) => k.given) || s.since > 45)) this.#begin();
    if (s.stage === "dark" && s.since > 6) this.#begin();
    if (s.stage === "won" && s.since > 3600) s.since = 3600;
    this.#past.push({ tick: s.tick, foes: s.foes.map(({ id, x, z }) => ({ id, x, z })) });
    if (this.#past.length > 60) this.#past.shift();
  }

  #keeper(n: 0 | 1, i: Input, dt: number): void {
    const s = this.state, k = s.keepers[n], before = k.swing;
    walk(k, i, n, s.gifts[0], dt);
    if (before < STRIKE && k.swing >= STRIKE) strike(this, k, this.#past.find((p) => p.tick === i.seen)?.foes ?? s.foes, s.gifts[1]);
    if (k.sea > 0 || k.stun > 0) return;
    if (i.use) this.#use(n, k);
    if (k.load && far(k, DOOR) < 1.5 && s.stage === "night") this.#feed(n);
  }
  #use(n: 0 | 1, k: Keeper): void {
    const s = this.state;
    if (k.load) { this.drop(k); return; }
    if ((s.stage === "shore" || s.stage === "won") && far(k, BELL) < 1.7) { this.tell("bell", BELL); this.#begin(s.stage === "won"); return; }
    if (s.stage === "dawn" && !k.given) { const g = GIFTS.findIndex((at) => far(k, at) < 1.3); if (g >= 0) { s.gifts[g]!++; k.given = true; this.tell("gift", GIFTS[g]!); } return; }
    const near = s.cargo.filter((c) => (c.barrel ? (c.by & (1 << n)) === 0 : c.by === 0) && far(c, k) < (c.barrel ? 1.7 : 1.4)).sort((a, b) => far(a, k) - far(b, k))[0];
    if (!near) return;
    near.by |= 1 << n; k.load = near.barrel ? 2 : 1; k.swing = -1; this.tell("take", near);
  }
  /** Lets go of what one carries. */
  drop(k: Keeper): void {
    const bit = 1 << this.state.keepers.indexOf(k), c = this.state.cargo.find((c) => c.by & bit);
    k.load = 0;
    if (c) { c.by &= ~bit; if (!c.by) { c.x = k.x + Math.sin(k.yaw) * 0.5; c.z = k.z + Math.cos(k.yaw) * 0.5; } this.tell("drop", c); }
  }
  #feed(n: 0 | 1): void {
    const s = this.state, c = s.cargo.find((c) => c.by & (1 << n));
    if (!c) return;
    for (const [m, k] of s.keepers.entries()) if (c.by & (1 << m)) { k.load = 0; k.fed += c.barrel ? 2 : 1; }
    s.cargo.splice(s.cargo.indexOf(c), 1); s.fuel = Math.min(100, s.fuel + (c.barrel ? 40 : 11)); this.tell("feed");
  }
  /** What is carried goes along; a barrel between two holds them together. */
  #carry(): void {
    const s = this.state, [a, b] = s.keepers;
    for (const c of s.cargo) {
      if (!c.by) continue;
      if (c.by < 3) { const k = s.keepers[c.by - 1]!; k.load = c.barrel ? 2 : 1; c.x = k.x + Math.sin(k.yaw) * (c.barrel ? 0.75 : 0); c.z = k.z + Math.cos(k.yaw) * (c.barrel ? 0.75 : 0); continue; }
      a.load = b.load = 3;
      const d = far(a, b), pull = Math.max(-0.12, Math.min(0.12, (d - 1.7) / 2));
      if (d > 3.2) { this.drop(b); continue; }
      if (d > 0.01) { const x = ((b.x - a.x) / d) * pull, z = ((b.z - a.z) / d) * pull; if (inland(a.x + x, a.z + z) > 0.045) { a.x += x; a.z += z; } if (inland(b.x - x, b.z - z) > 0.045) { b.x -= x; b.z -= z; } }
      c.x = (a.x + b.x) / 2; c.z = (a.z + b.z) / 2;
    }
  }

  #begin(again = false): void {
    const s = this.state;
    if (again) { s.night = 0; s.home = 0; s.gifts = [0, 0, 0]; for (const k of s.keepers) k.fed = k.felled = 0; }
    s.fuel = 60; s.ships = [0, 0, 0]; s.wave = -1; s.foes = []; s.cargo = [];
    for (const k of s.keepers) { k.given = false; k.load = 0; }
    this.#clocks = { wood: 0.5, barrel: 12, crab: 8, shade: 16, wave: s.night === 0 ? 46 : 20, old: s.night === 2 };
    this.#go("night"); this.tell("night");
    for (let i = 0; i < 3; i++) this.#wash(false);
  }
  /** The sea brings wood, or a barrel. */
  #wash(barrel: boolean): void {
    for (let i = 0; i < 40; i++) {
      const at = shore(this.random.float(0, Math.PI * 2), this.random.float(0.08, 0.2)), c: Cargo = { id: 0, barrel, by: 0, ...at };
      if (at.z < -6 || SOLID.some((o) => far(o, at) < o.r + 0.8) || this.state.cargo.some((o) => far(o, at) < 1.5)) continue;
      c.id = this.next(); this.state.cargo.push(c);
      return;
    }
  }
  #night(dt: number): void {
    const s = this.state, c = this.#clocks, long = NIGHTS[s.night]!, before = s.since - dt;
    s.fuel = Math.max(0, s.fuel - (1.85 + 0.55 * s.night) * 0.86 ** s.gifts[2] * dt);
    if ((c.wood -= dt) < 0) { c.wood = 3.6; if (s.cargo.filter((o) => !o.barrel).length < 5) this.#wash(false); }
    if ((c.barrel -= dt) < 0) { c.barrel = 24; if (!s.cargo.some((o) => o.barrel)) this.#wash(true); }
    const end = long - 6;
    if ((c.crab -= dt) < 0) { c.crab = this.random.float(6, 9) - 1.8 * s.night; if (s.since < end && s.foes.length < 9) emerge(this, CRAB); }
    if ((c.shade -= dt) < 0) { c.shade = this.random.float(13, 18) - 3.5 * s.night; if (s.night > 0 && s.since < end && s.foes.filter((f) => f.kind === SHADE).length < 3) emerge(this, SHADE); }
    if (c.old && s.since > 26) { c.old = false; emerge(this, OLD); }
    foesStep(this, dt);
    this.#wave(dt);
    for (const [i, part] of SHIPS.entries()) {
      const at = part * long, passed = (t: number) => before < t && s.since >= t;
      if (passed(at - 12)) this.tell("ship");
      if (passed(at)) { const home = s.fuel >= BRIGHT; s.ships[i] = home ? 1 : 2; if (home) s.home++; this.tell(home ? "horn" : "wreck"); if (!home) for (let n = 0; n < 2; n++) this.#wash(false); }
    }
    if (s.since < long) return;
    for (const k of s.keepers) this.drop(k);
    s.cargo = []; s.foes = []; s.wave = -1;
    if (s.ships.filter((v) => v === 1).length < 2) { s.home -= s.ships.filter((v) => v === 1).length; this.#go("dark"); this.tell("dark"); }
    else if (s.night === 2) { this.#go("won"); this.tell("won"); }
    else { s.night++; this.#go("dawn"); this.tell("dawn"); }
  }
  #wave(dt: number): void {
    const s = this.state, c = this.#clocks;
    if (s.wave < 0) { if ((c.wave -= dt) < 0) { c.wave = 27 - 3 * s.night; s.wave = 0; s.side = this.random.float(-0.3, Math.PI + 0.3); this.tell("warn", BELL); } return; }
    const before = s.wave;
    s.wave += dt;
    if (before < WARNING && s.wave >= WARNING) this.tell("wave", shore(s.side));
    if (s.wave > WARNING + 0.35 && s.wave < WARNING + WASH - 0.2) {
      for (const k of s.keepers) if (k.sea === 0 && washed(k.x, k.z, s.side)) { this.drop(k); k.sea = 2.6; k.stun = 0; this.tell("swept", k); }
      s.cargo = s.cargo.filter((o) => o.by || !washed(o.x, o.z, s.side));
      for (const f of s.foes) if (f.act !== 5 && drowned(f) && washed(f.x, f.z, s.side)) this.#swept(f);
    }
    if (s.wave > WARNING + WASH) s.wave = -1;
  }
  #swept(f: Foe): void { f.act = 5; f.time = 0; f.yaw = Math.atan2(-Math.cos(this.state.side), -Math.sin(this.state.side)); this.tell("gone", f); }
}
