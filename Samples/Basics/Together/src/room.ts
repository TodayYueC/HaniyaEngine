// Who plays, where they are and who has how many apples, the same on every computer. One of them is the host: it decides
// about everything that only one can have. Everybody moves themself at once, without waiting for an answer, and shows the
// others a moment in the past, so that late and lost messages are not seen.
import { SeededRng } from "@haniya/engine";
import type { Host, Link, Network, Peer } from "@haniya/engine";

export type Place = readonly [x: number, z: number];
export interface Player { id: number; apples: number; here: boolean; path: { time: number; x: number; z: number }[]; }
export interface Apple { x: number; z: number; round: number; }
interface World { players: [id: number, apples: number, here: boolean][]; apples: Apple[]; }

// To the host. key is what it gave out before, so that who comes back is the same player.
type Ask = { hello: string | null } | { take: number; round: number };
// From the host.
type Tell = { you: number; key: string; world: World } | { player: [number, number, boolean] } | { index: number; apple: Apple };

const EVERY = 3;       // Steps between two messages with places: 20 a second.
const BEHIND = 0.15;   // Seconds in the past at which others are shown: more than the time between messages and what delays them.
const APPLES = 12, SIZE = 9;
export const PORT = 7777;

export class Room {
  readonly players = new Map<number, Player>();
  apples: Apple[] = [];
  /** Number of this player, 0 before the host has said it and on servers. */
  me = 0;
  problem = "";
  #host: Host | null = null;
  #link: Link | null = null;
  #keys = new Map<string, number>();        // Host: who has which key.
  #peers = new Map<Peer, number>();         // Host: who is behind a connection.
  #key: string | null = null;
  #greeted = false;
  #time = 0; #step = 0; #again = 0;
  #random: SeededRng;

  private constructor(private net: Network, private address: string | null, seed: number) { this.#random = new SeededRng(seed); }

  /** plays: false for a server, which only decides. */
  static open(net: Network, plays: boolean, seed: number, port = PORT): Room {
    const room = new Room(net, null, seed);
    room.#host = net.host({ port, peers: 8, timeout: 5 });
    room.apples = Array.from({ length: APPLES }, () => room.#newApple(0));
    if (plays) room.#welcome(room.me = 1);
    return room;
  }
  static join(net: Network, address: string): Room {
    const room = new Room(net, address, 0);
    room.#link = net.join(address, { timeout: 5 });
    return room;
  }

  get hosting(): boolean { return this.#host !== null; }
  get over(): boolean { return this.problem !== ""; }
  get status(): string {
    if (this.problem) return this.problem;
    if (this.#host) return this.#host.state === "open" ? `Hosting at ${[...this.#host.addresses, "127.0.0.1"][0]}:${this.#host.port}` : "Opening";
    if (this.#link?.state === "open") return `At ${this.address}, ${Math.round(this.#link.ping * 1000)} ms`;
    return this.#key ? "The connection is lost, trying again" : `Looking for ${this.address}`;
  }

  /** Once a step. `place` is where this player is now. */
  update(dt: number, place: Place): void {
    this.#time += dt;
    this.#step++;
    if (this.me) this.#moved(this.me, place);
    if (this.#host) this.#serve(this.#host);
    else if (this.#link) this.#follow(this.#link, dt, place);
  }

  /** Asks for an apple. Whoever asks the host first gets it. */
  take(index: number): void {
    const { round } = this.apples[index]!;
    if (this.#host) this.#give(this.me, index, round);
    else if (this.#link?.state === "open") this.#link.send(JSON.stringify({ take: index, round } satisfies Ask));
  }

  /** Where to show a player. */
  placeOf(player: Player): Place {
    const { path } = player, time = this.#time - (player.id === this.me ? 0 : BEHIND);
    const next = path.findIndex((p) => p.time > time);
    if (next <= 0) { const p = path[next === 0 ? 0 : path.length - 1]; return p ? [p.x, p.z] : [0, 0]; }
    const a = path[next - 1]!, b = path[next]!, part = (time - a.time) / (b.time - a.time);
    return [a.x + (b.x - a.x) * part, a.z + (b.z - a.z) * part];
  }

  close(): void { this.#host?.close(); this.#link?.close(); }

  #moved(id: number, [x, z]: Place): void {
    const player = this.players.get(id);
    if (!player) return;
    player.path.push({ time: this.#time, x, z });
    if (player.path.length > 60) player.path.shift();
  }
  #set([id, apples, here]: [number, number, boolean]): void {
    const player = this.players.get(id) ?? { id, apples, here, path: [] };
    if (here && !player.here) player.path = [];
    this.players.set(id, Object.assign(player, { apples, here }));
  }

  // The host.
  #serve(host: Host): void {
    if (host.error) { this.problem = `Cannot host: ${host.error.message}`; return; }
    for (const event of host.receive()) {
      if (event.type === "left") {
        const id = this.#peers.get(event.peer);
        this.#peers.delete(event.peer);
        if (id !== undefined && ![...this.#peers.values()].includes(id)) this.#changed(id, { here: false });
      } else if (event.type === "message") {
        const id = this.#peers.get(event.peer);
        if (typeof event.data !== "string") {
          const [x, z] = new Float32Array(event.data.buffer);
          if (id !== undefined && x !== undefined && z !== undefined) this.#moved(id, [x, z]);
          continue;
        }
        const ask = JSON.parse(event.data) as Ask;
        if ("hello" in ask) {
          const known = this.#keys.get(ask.hello ?? ""), next = known ?? Math.max(0, ...this.players.keys()) + 1;
          const key = known === undefined ? this.#random.next().toString(36).slice(2) : ask.hello!;
          this.#keys.set(key, next);
          this.#peers.set(event.peer, next);
          this.#welcome(next);
          event.peer.send(JSON.stringify({ you: next, key, world: { players: [...this.players.values()].map((p) => [p.id, p.apples, p.here]), apples: this.apples } } satisfies Tell));
        } else if (id !== undefined) this.#give(id, ask.take, ask.round);
      }
    }
    if (this.#step % EVERY === 0 && host.state === "open" && this.#peers.size) {
      const here = [...this.players.values()].filter((p) => p.here && p.path.length);
      host.send(new Float32Array(here.flatMap((p) => [p.id, p.path.at(-1)!.x, p.path.at(-1)!.z])), { reliable: false });
    }
  }
  #tell(what: Tell): void { if (this.#host?.state === "open") this.#host.send(JSON.stringify(what)); }
  #welcome(id: number): void {
    if (this.players.has(id)) this.#changed(id, { here: true });
    else { this.#set([id, 0, true]); this.#tell({ player: [id, 0, true] }); }
  }
  #changed(id: number, change: { here?: boolean; apples?: number }): void {
    const player = this.players.get(id)!;
    this.#set([id, change.apples ?? player.apples, change.here ?? player.here]);
    this.#tell({ player: [id, player.apples, player.here] });
  }
  #give(id: number, index: number, round: number): void {
    const apple = this.apples[index];
    if (apple?.round !== round) return;  // Somebody else was faster.
    this.apples[index] = this.#newApple(round + 1);
    this.#tell({ index, apple: this.apples[index]! });
    this.#changed(id, { apples: this.players.get(id)!.apples + 1 });
  }
  #newApple(round: number): Apple { return { x: this.#random.float(-SIZE, SIZE), z: this.#random.float(-SIZE, SIZE) * 0.6, round }; }

  // Everybody else.
  #follow(link: Link, dt: number, place: Place): void {
    for (const message of link.receive()) {
      if (typeof message !== "string") {
        const places = new Float32Array(message.buffer);
        for (let i = 0; i + 2 < places.length; i += 3) if (places[i] !== this.me) this.#moved(places[i]!, [places[i + 1]!, places[i + 2]!]);
        continue;
      }
      const told = JSON.parse(message) as Tell;
      if ("you" in told) {
        this.me = told.you;
        this.#key = told.key;
        this.apples = told.world.apples;
        for (const player of told.world.players) this.#set(player);
      } else if ("player" in told) this.#set(told.player);
      else this.apples[told.index] = told.apple;
    }
    if (link.state === "open") {
      if (!this.#greeted) { this.#greeted = true; link.send(JSON.stringify({ hello: this.#key } satisfies Ask)); }
      else if (this.me && this.#step % EVERY === 0) link.send(new Float32Array(place), { reliable: false });
    } else if (link.state === "closed") {
      if (!link.error) this.problem = "The host has ended the game";
      else if (!this.#key) this.problem = link.error.code === "full" ? "The game is full" : `Nobody hosts a game at ${this.address}`;
      else if ((this.#again += dt) > 1) {  // Come back, with the key.
        this.#again = 0;
        this.#greeted = false;
        this.#link = this.net.join(this.address!, { timeout: 5 });
      }
    }
  }
}
