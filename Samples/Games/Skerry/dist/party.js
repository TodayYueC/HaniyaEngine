import { turnTo } from "./isle";
import { still, walk } from "./keeper";
import { think } from "./mate";
import { copy, newState, pack, unpack } from "./state";
const VERSION = 1, EVERY = 3, BEHIND = 9, REPEAT = 14, TIMEOUT = 4;
const PORT = 7717;
class Party {
  constructor(net, address, key) {
    this.net = net;
    this.address = address;
    this.key = key;
    this.me = address ? 1 : 0;
  }
  problem = "";
  /** What to hear and see since the last step. */
  events = [];
  me;
  #rules = null;
  #host = null;
  #link = null;
  #step = 0;
  #seq = 0;
  // The host.
  #peer = null;
  #key = "";
  #queue = [];
  #late = 0;
  // Who joined.
  #greeted = false;
  #known = false;
  #again = 0;
  #states = [];
  #offset = 0;
  #sent = [];
  #own = null;
  #off = [0, 0];
  #waiting = [];
  #shown = newState();
  static alone(net, rules) {
    const p = new Party(net, "", "");
    p.#rules = rules;
    return p;
  }
  static host(net, rules, port = PORT) {
    const p = Party.alone(net, rules);
    p.#host = net.host({ port, peers: 4, timeout: TIMEOUT });
    return p;
  }
  /** key: any word that this computer keeps, so that who comes back gets the own place again. */
  static join(net, address, key) {
    const p = new Party(net, address.includes(":") ? address : `${address}:${PORT}`, key);
    p.#link = net.join(p.address, { timeout: TIMEOUT });
    return p;
  }
  get online() {
    return this.#host !== null || this.#link !== null;
  }
  get hosting() {
    return this.#host !== null;
  }
  get port() {
    return this.#host?.state === "open" ? this.#host.port : 0;
  }
  get addresses() {
    return this.#host?.state === "open" ? this.#host.addresses.map((a) => `${a}:${this.#host.port}`) : [];
  }
  /** Whether the other one is a person who is there. */
  get together() {
    return this.#rules ? this.#peer !== null : this.#known && this.#link?.state === "open";
  }
  /** Who joined: nothing is known yet, or the connection is lost and is being tried again. */
  get waiting() {
    return this.#link !== null && !(this.#known && this.#link.state === "open");
  }
  /** Whether there is an island to show, also while the connection is lost. */
  get begun() {
    return this.#rules !== null || this.#own !== null;
  }
  get ping() {
    return this.#peer?.ping ?? this.#link?.ping ?? 0;
  }
  get rules() {
    return this.#rules;
  }
  /** What to show now. */
  get state() {
    return this.#rules ? this.#rules.state : this.#shown;
  }
  /** Once a step, with what this player does. */
  update(dt, wish) {
    this.events = [];
    this.#step++;
    if (this.problem) return;
    if (this.#rules) this.#decide(this.#rules, dt, wish);
    else if (this.#link) this.#follow(this.#link, dt, wish);
  }
  close() {
    this.#host?.close();
    this.#link?.close();
  }
  // The host.
  #decide(rules, dt, wish) {
    if (this.#host) this.#listen(this.#host);
    const mine = { ...wish, seq: ++this.#seq, seen: rules.state.tick }, k = rules.state.keepers[1];
    let theirs;
    if (this.#peer) {
      theirs = this.#queue.splice(0, this.#queue.length > 5 ? 2 : 1);
      this.#late = theirs.length ? 0 : this.#late + 1;
      if (this.#late > 60) theirs = [still(k.seq, rules.state.tick)];
    } else theirs = [think(rules.state, 1, k.seq)];
    k.bot = this.#peer === null;
    rules.state.keepers[0].bot = false;
    rules.step([[mine], theirs], dt);
    this.events = rules.events;
    rules.events = [];
    if (!this.#peer?.connected) return;
    if (this.events.length) this.#peer.send(JSON.stringify({ tick: rules.state.tick, events: this.events }));
    if (this.#step % EVERY === 0) this.#peer.send(pack(rules.state), { reliable: false });
  }
  #listen(host) {
    if (host.error) {
      this.problem = "port";
      return;
    }
    for (const event of host.receive()) {
      if (event.type === "left") {
        if (event.peer === this.#peer) {
          this.#peer = null;
          this.#queue = [];
        }
      } else if (event.type === "message") {
        if (typeof event.data === "string") this.#greet(event.peer, event.data);
        else if (event.peer === this.#peer) this.#take(new Float32Array(event.data.slice().buffer));
      }
    }
  }
  #greet(peer, text) {
    const tell = (t) => peer.send(JSON.stringify(t));
    let hello = 0, key = "";
    try {
      ({ hello, key } = JSON.parse(text));
    } catch {
      hello = 0;
    }
    if (hello !== VERSION || typeof key !== "string") {
      tell({ sorry: "version" });
      peer.close();
      return;
    }
    if (this.#peer && this.#key !== key) {
      tell({ sorry: "full" });
      peer.close();
      return;
    }
    this.#peer?.close();
    const rules = this.#rules, k = rules.state.keepers[1];
    this.#peer = peer;
    this.#key = key;
    this.#queue = [];
    this.#late = 0;
    k.seq = 0;
    tell({ welcome: rules.state.tick });
  }
  #take(numbers) {
    const last = this.#queue.at(-1)?.seq ?? this.#rules.state.keepers[1].seq;
    for (let i = 0; i + 5 <= numbers.length; i += 5) {
      const [seq, x, z, bits, seen] = numbers.subarray(i, i + 5);
      if (![seq, x, z, bits, seen].every(Number.isFinite)) return;
      if (seq > (this.#queue.at(-1)?.seq ?? last)) this.#queue.push({ seq, x, z, use: (bits & 1) > 0, hit: (bits & 2) > 0, seen });
    }
    if (this.#queue.length > 30) this.#queue.splice(0, this.#queue.length - 4);
  }
  // Who joined.
  #follow(link, dt, wish) {
    for (const message of link.receive()) try {
      if (typeof message !== "string") {
        this.#heard(unpack(new Int16Array(message.slice().buffer)), dt);
        continue;
      }
      const told = JSON.parse(message);
      if ("sorry" in told) {
        this.problem = told.sorry;
        link.close();
        return;
      }
      if ("welcome" in told) {
        this.#known = true;
        this.#states = [];
        this.#sent = [];
        this.#seq = 0;
        this.#own = null;
      } else this.#waiting.push(told);
    } catch (e) {
      console.log(`the host said something else: ${e.message}`);
      this.problem = "version";
      link.close();
      return;
    }
    if (link.state === "open" && !this.#greeted) {
      this.#greeted = true;
      link.send(JSON.stringify({ hello: VERSION, key: this.key }));
    }
    if (link.state === "closed") {
      if (!link.error) this.problem = "closed";
      else if (!this.#known) this.problem = link.error.code === "full" ? "full" : "nobody";
      else if ((this.#again += dt) > 0.7) {
        this.#again = 0;
        this.#greeted = false;
        this.#link = this.net.join(this.address, { timeout: TIMEOUT });
      }
      return;
    }
    if (link.state !== "open" || !this.#own || !this.#states.length) return;
    const seen = Math.round(this.#step + this.#offset - BEHIND), input = { ...wish, seq: ++this.#seq, seen };
    this.#sent.push(input);
    if (this.#sent.length > 120) this.#sent.shift();
    walk(this.#own, input, 1, this.#states.at(-1).gifts[0], dt);
    if (this.#step % 2 === 0) link.send(Float32Array.from(this.#sent.slice(-REPEAT).flatMap((i) => [i.seq, i.x, i.z, Number(i.use) | Number(i.hit) << 1, i.seen])), { reliable: false });
    this.#show(seen);
  }
  /** Takes in what the host has decided, and computes again what one did since. */
  #heard(s, dt) {
    const off = s.tick - this.#step;
    if (!this.#states.length || Math.abs(off - this.#offset) > 40) {
      this.#offset = off;
      this.#states = [];
    } else this.#offset += (off - this.#offset) * 0.06;
    if (s.tick <= (this.#states.at(-1)?.tick ?? -1)) return;
    this.#states.push(s);
    if (this.#states.length > 30) this.#states.shift();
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
  #show(tick) {
    const all = this.#states, next = all.findIndex((s2) => s2.tick > tick), a = all[next < 0 ? all.length - 1 : Math.max(0, next - 1)], b = next < 0 ? a : all[next], t = a === b ? 0 : Math.max(0, (tick - a.tick) / (b.tick - a.tick)), s = copy(a);
    s.tick = tick;
    const between = (v, w) => {
      if (!w || Math.hypot(w.x - v.x, w.z - v.z) > 3) return;
      v.x += (w.x - v.x) * t;
      v.z += (w.z - v.z) * t;
      if (v.yaw !== void 0) v.yaw += turnTo(v.yaw, w.yaw) * t;
    };
    between(s.keepers[0], b.keepers[0]);
    for (const f of s.foes) {
      between(f, b.foes.find((o) => o.id === f.id));
    }
    for (const c of s.cargo) between(c, b.cargo.find((o) => o.id === c.id));
    this.#off = [this.#off[0] * 0.86, this.#off[1] * 0.86];
    const own = this.#own;
    s.keepers[1] = { ...own, x: own.x + this.#off[0], z: own.z + this.#off[1] };
    for (const c of s.cargo) if (c.by === 2) {
      c.x = s.keepers[1].x + Math.sin(own.yaw) * (c.barrel ? 0.75 : 0);
      c.z = s.keepers[1].z + Math.cos(own.yaw) * (c.barrel ? 0.75 : 0);
    }
    this.#shown = s;
    while (this.#waiting.length && this.#waiting[0].tick <= tick) this.events.push(...this.#waiting.shift().events);
  }
}
export {
  PORT,
  Party
};
