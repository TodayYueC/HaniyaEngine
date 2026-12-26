// Two keepers on two computers. The host decides everything. The one who joined sends inputs, sees the own steps at once, computed
// from the same rules, and everything else a moment late, so that late and lost messages are not seen.
import type { Host, Link, Network, Peer } from "@haniya/engine";
import { turnTo } from "./isle";
import { still, walk, type Input } from "./keeper";
import { think } from "./mate";
import { Rules, type Event } from "./rules";
import { copy, newState, pack, unpack, type Keeper, type State } from "./state";

const VERSION = 1, EVERY = 3, /** Steps in the past at which others are shown. */ BEHIND = 9, /** Inputs in each message, so that lost ones come again. */ REPEAT = 14, TIMEOUT = 4;
export const PORT = 7717;
export type Problem = "" | "closed" | "nobody" | "full" | "version" | "port";
type Hello = { hello: number; key: string };
type Tell = { welcome: State["tick"] } | { sorry: "full" | "version" } | { tick: number; events: Event[] };

export class Party {
  problem: Problem = "";
  /** What to hear and see since the last step. */
  events: Event[] = [];
  readonly me: 0 | 1;
  #rules: Rules | null = null; #host: Host | null = null; #link: Link | null = null;
  #step = 0; #seq = 0;
  // The host.
  #peer: Peer | null = null; #key = ""; #queue: Input[] = []; #late = 0;
  // Who joined.
  #greeted = false; #known = false; #again = 0; #states: State[] = []; #offset = 0; #sent: Input[] = []; #own: Keeper | null = null; #off = [0, 0] as [number, number]; #waiting: { tick: number; events: Event[] }[] = []; #shown = newState();

  private constructor(private net: Network, private address: string, private key: string) { this.me = address ? 1 : 0; }
  static alone(net: Network, rules: Rules): Party { const p = new Party(net, "", ""); p.#rules = rules; return p; }
  static host(net: Network, rules: Rules, port = PORT): Party { const p = Party.alone(net, rules); p.#host = net.host({ port, peers: 4, timeout: TIMEOUT }); return p; }
  /** key: any word that this computer keeps, so that who comes back gets the own place again. */
  static join(net: Network, address: string, key: string): Party {
    const p = new Party(net, address.includes(":") ? address : `${address}:${PORT}`, key);
    p.#link = net.join(p.address, { timeout: TIMEOUT });
    return p;
  }

  get online(): boolean { return this.#host !== null || this.#link !== null; }
  get hosting(): boolean { return this.#host !== null; }
  get port(): number { return this.#host?.state === "open" ? this.#host.port : 0; }
  get addresses(): string[] { return this.#host?.state === "open" ? this.#host.addresses.map((a) => `${a}:${this.#host!.port}`) : []; }
  /** Whether the other one is a person who is there. */
  get together(): boolean { return this.#rules ? this.#peer !== null : this.#known && this.#link?.state === "open"; }
  /** Who joined: nothing is known yet, or the connection is lost and is being tried again. */
  get waiting(): boolean { return this.#link !== null && !(this.#known && this.#link.state === "open"); }
  /** Whether there is an island to show, also while the connection is lost. */
  get begun(): boolean { return this.#rules !== null || this.#own !== null; }
  get ping(): number { return this.#peer?.ping ?? this.#link?.ping ?? 0; }
  get rules(): Rules | null { return this.#rules; }
  /** What to show now. */
  get state(): State { return this.#rules ? this.#rules.state : this.#shown; }

  /** Once a step, with what this player does. */
  update(dt: number, wish: Pick<Input, "x" | "z" | "use" | "hit">): void {
    this.events = []; this.#step++;
    if (this.problem) return;
    if (this.#rules) this.#decide(this.#rules, dt, wish); else if (this.#link) this.#follow(this.#link, dt, wish);
  }
  close(): void { this.#host?.close(); this.#link?.close(); }

  // The host.
  #decide(rules: Rules, dt: number, wish: Pick<Input, "x" | "z" | "use" | "hit">): void {
    if (this.#host) this.#listen(this.#host);
    const mine: Input = { ...wish, seq: ++this.#seq, seen: rules.state.tick }, k = rules.state.keepers[1];
    let theirs: Input[];
    if (this.#peer) {
      // One for every step; two while there are too many, and none while they are late.
      theirs = this.#queue.splice(0, this.#queue.length > 5 ? 2 : 1);
      this.#late = theirs.length ? 0 : this.#late + 1;
      if (this.#late > 60) theirs = [still(k.seq, rules.state.tick)];
    } else theirs = [think(rules.state, 1, k.seq)];
    k.bot = this.#peer === null; rules.state.keepers[0].bot = false;
    rules.step([[mine], theirs], dt);
    this.events = rules.events; rules.events = [];
    if (!this.#peer?.connected) return;
    if (this.events.length) this.#peer.send(JSON.stringify({ tick: rules.state.tick, events: this.events } satisfies Tell));
    if (this.#step % EVERY === 0) this.#peer.send(pack(rules.state), { reliable: false });
  }
  #listen(host: Host): void {
    if (host.error) { this.problem = "port"; return; }
    for (const event of host.receive()) {
      if (event.type === "left") { if (event.peer === this.#peer) { this.#peer = null; this.#queue = []; } }
      else if (event.type === "message") {
        if (typeof event.data === "string") this.#greet(event.peer, event.data);
        else if (event.peer === this.#peer) this.#take(new Float32Array(event.data.slice().buffer));
      }
    }
  }
  #greet(peer: Peer, text: string): void {
    const tell = (t: Tell) => peer.send(JSON.stringify(t)); let hello = 0, key = "";
    // Anybody can send anything to an open port.
    try { ({ hello, key } = JSON.parse(text) as Hello); } catch { hello = 0; }
    if (hello !== VERSION || typeof key !== "string") { tell({ sorry: "version" }); peer.close(); return; }
    // The same person may be back before the old connection counts as lost.
    if (this.#peer && this.#key !== key) { tell({ sorry: "full" }); peer.close(); return; }
    this.#peer?.close();
    const rules = this.#rules!, k = rules.state.keepers[1];
    this.#peer = peer; this.#key = key; this.#queue = []; this.#late = 0;
    k.seq = 0;
    tell({ welcome: rules.state.tick });
  }
  #take(numbers: Float32Array): void {
    const last = this.#queue.at(-1)?.seq ?? this.#rules!.state.keepers[1].seq;
    for (let i = 0; i + 5 <= numbers.length; i += 5) {
      const [seq, x, z, bits, seen] = numbers.subarray(i, i + 5) as unknown as [number, number, number, number, number];
      if (![seq, x, z, bits, seen].every(Number.isFinite)) return;
      if (seq > (this.#queue.at(-1)?.seq ?? last)) this.#queue.push({ seq, x, z, use: (bits & 1) > 0, hit: (bits & 2) > 0, seen });
    }
    if (this.#queue.length > 30) this.#queue.splice(0, this.#queue.length - 4);
  }

  // Who joined.
  #follow(link: Link, dt: number, wish: Pick<Input, "x" | "z" | "use" | "hit">): void {
    for (const message of link.receive()) try {
      if (typeof message !== "string") { this.#heard(unpack(new Int16Array(message.slice().buffer)), dt); continue; }
      const told = JSON.parse(message) as Tell;
      if ("sorry" in told) { this.problem = told.sorry; link.close(); return; }
      if ("welcome" in told) { this.#known = true; this.#states = []; this.#sent = []; this.#seq = 0; this.#own = null; } else this.#waiting.push(told);
    } catch (e) { console.log(`the host said something else: ${(e as Error).message}`); this.problem = "version"; link.close(); return; }
    if (link.state === "open" && !this.#greeted) { this.#greeted = true; link.send(JSON.stringify({ hello: VERSION, key: this.key } satisfies Hello)); }
    if (link.state === "closed") {
      if (!link.error) this.problem = "closed";
      else if (!this.#known) this.problem = link.error.code === "full" ? "full" : "nobody";
      else if ((this.#again += dt) > 0.7) { this.#again = 0; this.#greeted = false; this.#link = this.net.join(this.address, { timeout: TIMEOUT }); }
      return;
    }
    if (link.state !== "open" || !this.#own || !this.#states.length) return;
    const seen = Math.round(this.#step + this.#offset - BEHIND), input: Input = { ...wish, seq: ++this.#seq, seen };
    this.#sent.push(input); if (this.#sent.length > 120) this.#sent.shift();
    walk(this.#own, input, 1, this.#states.at(-1)!.gifts[0], dt);
    if (this.#step % 2 === 0) link.send(Float32Array.from(this.#sent.slice(-REPEAT).flatMap((i) => [i.seq, i.x, i.z, Number(i.use) | Number(i.hit) << 1, i.seen])), { reliable: false });
    this.#show(seen);
  }
  /** Takes in what the host has decided, and computes again what one did since. */
  #heard(s: State, dt: number): void {
    const off = s.tick - this.#step;
    if (!this.#states.length || Math.abs(off - this.#offset) > 40) { this.#offset = off; this.#states = []; } else this.#offset += (off - this.#offset) * 0.06;
    if (s.tick <= (this.#states.at(-1)?.tick ?? -1)) return;
    this.#states.push(s); if (this.#states.length > 30) this.#states.shift();
    const own = { ...s.keepers[1] }, before = this.#own;
    this.#sent = this.#sent.filter((i) => i.seq > own.seq);
    for (const i of this.#sent) walk(own, i, 1, s.gifts[0], dt);
    if (before) {
      const x = before.x + this.#off[0] - own.x, z = before.z + this.#off[1] - own.z;
      this.#off = Math.hypot(x, z) > 2.5 ? [0, 0] : [x, z];
    }
    this.#own = own;
  }
  /** Between the two states around this moment. */
  #show(tick: number): void {
    const all = this.#states, next = all.findIndex((s) => s.tick > tick), a = all[next < 0 ? all.length - 1 : Math.max(0, next - 1)]!, b = next < 0 ? a : all[next]!, t = a === b ? 0 : Math.max(0, (tick - a.tick) / (b.tick - a.tick)), s = copy(a);
    s.tick = tick;
    const between = (v: { x: number; z: number; yaw?: number }, w: typeof v | undefined) => { if (!w || Math.hypot(w.x - v.x, w.z - v.z) > 3) return; v.x += (w.x - v.x) * t; v.z += (w.z - v.z) * t; if (v.yaw !== undefined) v.yaw += turnTo(v.yaw, w.yaw!) * t; };
    between(s.keepers[0], b.keepers[0]);
    for (const f of s.foes) { between(f, b.foes.find((o) => o.id === f.id)); }
    for (const c of s.cargo) between(c, b.cargo.find((o) => o.id === c.id));
    this.#off = [this.#off[0] * 0.86, this.#off[1] * 0.86];
    const own = this.#own!;
    s.keepers[1] = { ...own, x: own.x + this.#off[0], z: own.z + this.#off[1] };
    for (const c of s.cargo) if (c.by === 2) { c.x = s.keepers[1].x + Math.sin(own.yaw) * (c.barrel ? 0.75 : 0); c.z = s.keepers[1].z + Math.cos(own.yaw) * (c.barrel ? 0.75 : 0); }
    this.#shown = s;
    while (this.#waiting.length && this.#waiting[0]!.tick <= tick) this.events.push(...this.#waiting.shift()!.events);
  }
}
