import { SeededRng } from "@haniya/engine";
const EVERY = 3;
const BEHIND = 0.15;
const APPLES = 12, SIZE = 9;
const PORT = 7777;
class Room {
  constructor(net, address, seed) {
    this.net = net;
    this.address = address;
    this.#random = new SeededRng(seed);
  }
  players = /* @__PURE__ */ new Map();
  apples = [];
  /** Number of this player, 0 before the host has said it and on servers. */
  me = 0;
  problem = "";
  #host = null;
  #link = null;
  #keys = /* @__PURE__ */ new Map();
  // Host: who has which key.
  #peers = /* @__PURE__ */ new Map();
  // Host: who is behind a connection.
  #key = null;
  #greeted = false;
  #time = 0;
  #step = 0;
  #again = 0;
  #random;
  /** plays: false for a server, which only decides. */
  static open(net, plays, seed, port = PORT) {
    const room = new Room(net, null, seed);
    room.#host = net.host({ port, peers: 8, timeout: 5 });
    room.apples = Array.from({ length: APPLES }, () => room.#newApple(0));
    if (plays) room.#welcome(room.me = 1);
    return room;
  }
  static join(net, address) {
    const room = new Room(net, address, 0);
    room.#link = net.join(address, { timeout: 5 });
    return room;
  }
  get hosting() {
    return this.#host !== null;
  }
  get over() {
    return this.problem !== "";
  }
  get status() {
    if (this.problem) return this.problem;
    if (this.#host) return this.#host.state === "open" ? `Hosting at ${[...this.#host.addresses, "127.0.0.1"][0]}:${this.#host.port}` : "Opening";
    if (this.#link?.state === "open") return `At ${this.address}, ${Math.round(this.#link.ping * 1e3)} ms`;
    return this.#key ? "The connection is lost, trying again" : `Looking for ${this.address}`;
  }
  /** Once a step. `place` is where this player is now. */
  update(dt, place) {
    this.#time += dt;
    this.#step++;
    if (this.me) this.#moved(this.me, place);
    if (this.#host) this.#serve(this.#host);
    else if (this.#link) this.#follow(this.#link, dt, place);
  }
  /** Asks for an apple. Whoever asks the host first gets it. */
  take(index) {
    const { round } = this.apples[index];
    if (this.#host) this.#give(this.me, index, round);
    else if (this.#link?.state === "open") this.#link.send(JSON.stringify({ take: index, round }));
  }
  /** Where to show a player. */
  placeOf(player) {
    const { path } = player, time = this.#time - (player.id === this.me ? 0 : BEHIND);
    const next = path.findIndex((p) => p.time > time);
    if (next <= 0) {
      const p = path[next === 0 ? 0 : path.length - 1];
      return p ? [p.x, p.z] : [0, 0];
    }
    const a = path[next - 1], b = path[next], part = (time - a.time) / (b.time - a.time);
    return [a.x + (b.x - a.x) * part, a.z + (b.z - a.z) * part];
  }
  close() {
    this.#host?.close();
    this.#link?.close();
  }
  #moved(id, [x, z]) {
    const player = this.players.get(id);
    if (!player) return;
    player.path.push({ time: this.#time, x, z });
    if (player.path.length > 60) player.path.shift();
  }
  #set([id, apples, here]) {
    const player = this.players.get(id) ?? { id, apples, here, path: [] };
    if (here && !player.here) player.path = [];
    this.players.set(id, Object.assign(player, { apples, here }));
  }
  // The host.
  #serve(host) {
    if (host.error) {
      this.problem = `Cannot host: ${host.error.message}`;
      return;
    }
    for (const event of host.receive()) {
      if (event.type === "left") {
        const id = this.#peers.get(event.peer);
        this.#peers.delete(event.peer);
        if (id !== void 0 && ![...this.#peers.values()].includes(id)) this.#changed(id, { here: false });
      } else if (event.type === "message") {
        const id = this.#peers.get(event.peer);
        if (typeof event.data !== "string") {
          const [x, z] = new Float32Array(event.data.buffer);
          if (id !== void 0 && x !== void 0 && z !== void 0) this.#moved(id, [x, z]);
          continue;
        }
        const ask = JSON.parse(event.data);
        if ("hello" in ask) {
          const known = this.#keys.get(ask.hello ?? ""), next = known ?? Math.max(0, ...this.players.keys()) + 1;
          const key = known === void 0 ? this.#random.next().toString(36).slice(2) : ask.hello;
          this.#keys.set(key, next);
          this.#peers.set(event.peer, next);
          this.#welcome(next);
          event.peer.send(JSON.stringify({ you: next, key, world: { players: [...this.players.values()].map((p) => [p.id, p.apples, p.here]), apples: this.apples } }));
        } else if (id !== void 0) this.#give(id, ask.take, ask.round);
      }
    }
    if (this.#step % EVERY === 0 && host.state === "open" && this.#peers.size) {
      const here = [...this.players.values()].filter((p) => p.here && p.path.length);
      host.send(new Float32Array(here.flatMap((p) => [p.id, p.path.at(-1).x, p.path.at(-1).z])), { reliable: false });
    }
  }
  #tell(what) {
    if (this.#host?.state === "open") this.#host.send(JSON.stringify(what));
  }
  #welcome(id) {
    if (this.players.has(id)) this.#changed(id, { here: true });
    else {
      this.#set([id, 0, true]);
      this.#tell({ player: [id, 0, true] });
    }
  }
  #changed(id, change) {
    const player = this.players.get(id);
    this.#set([id, change.apples ?? player.apples, change.here ?? player.here]);
    this.#tell({ player: [id, player.apples, player.here] });
  }
  #give(id, index, round) {
    const apple = this.apples[index];
    if (apple?.round !== round) return;
    this.apples[index] = this.#newApple(round + 1);
    this.#tell({ index, apple: this.apples[index] });
    this.#changed(id, { apples: this.players.get(id).apples + 1 });
  }
  #newApple(round) {
    return { x: this.#random.float(-SIZE, SIZE), z: this.#random.float(-SIZE, SIZE) * 0.6, round };
  }
  // Everybody else.
  #follow(link, dt, place) {
    for (const message of link.receive()) {
      if (typeof message !== "string") {
        const places = new Float32Array(message.buffer);
        for (let i = 0; i + 2 < places.length; i += 3) if (places[i] !== this.me) this.#moved(places[i], [places[i + 1], places[i + 2]]);
        continue;
      }
      const told = JSON.parse(message);
      if ("you" in told) {
        this.me = told.you;
        this.#key = told.key;
        this.apples = told.world.apples;
        for (const player of told.world.players) this.#set(player);
      } else if ("player" in told) this.#set(told.player);
      else this.apples[told.index] = told.apple;
    }
    if (link.state === "open") {
      if (!this.#greeted) {
        this.#greeted = true;
        link.send(JSON.stringify({ hello: this.#key }));
      } else if (this.me && this.#step % EVERY === 0) link.send(new Float32Array(place), { reliable: false });
    } else if (link.state === "closed") {
      if (!link.error) this.problem = "The host has ended the game";
      else if (!this.#key) this.problem = link.error.code === "full" ? "The game is full" : `Nobody hosts a game at ${this.address}`;
      else if ((this.#again += dt) > 1) {
        this.#again = 0;
        this.#greeted = false;
        this.#link = this.net.join(this.address, { timeout: 5 });
      }
    }
  }
}
export {
  PORT,
  Room
};
