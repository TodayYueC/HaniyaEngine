// Picking apples together, each on their own computer. H hosts a game, J joins the one on this computer.
//   haniya preview Samples/Basics/Together -- --host
//   haniya preview Samples/Basics/Together -- --join 192.168.1.5:7777
//   haniya serve   Samples/Basics/Together -- --port 7777      a host without a window, that nobody plays on
import { Canvas, MeshInstance, Quat, Transform, defineAsset, defineMaterial, defineScene, defineSystem, gen, geometry } from "@haniya/engine";
import type { EntityId, StepContext } from "@haniya/engine";
import { PORT, Room } from "./room.js";

const SPEED = 5, REACH = 0.8;
const COLORS: [number, number, number, number][] = [[0.9, 0.35, 0.2, 1], [0.2, 0.45, 0.95, 1], [0.95, 0.75, 0.15, 1], [0.3, 0.75, 0.4, 1], [0.7, 0.35, 0.85, 1]];
const body = defineAsset("body", () => gen.mesh(geometry.capsule({ radius: 0.35, height: 0.8 })));
const apple = defineAsset("apple", () => gen.mesh(geometry.sphere({ radius: 0.22 })));
const cloth = defineMaterial("cloth", { baseColor: [1, 1, 1, 1], roughness: 0.6 });
const red = defineMaterial("red", { baseColor: [0.8, 0.06, 0.05, 1], roughness: 0.3 });

defineScene("meadow", (scene) => {
  scene.add("ground", { mesh: defineAsset("ground", () => gen.box({ width: 20, height: 0.2, depth: 13 })), material: defineMaterial("grass", { baseColor: [0.2, 0.36, 0.16, 1], roughness: 1 }), position: [0, -0.1, 0] });
  scene.add("camera", { lens: { layers: 1 }, position: [0, 12, 11], rotation: Quat.fromAxisAngle([1, 0, 0], -0.85) });
  scene.add("interface", { lens: { orthographic: true, height: 720, layers: 2, order: 1 }, position: [0, 0, 10] });
  scene.add("sun", { light: { kind: "directional", intensity: 1, castShadows: true }, rotation: Quat.fromAxisAngle([1, 0.4, 0], -0.9) });
});

export let room: Room | null = null;
let place: [number, number] = [0, 0], asked = new Set<string>(), sign: EntityId | undefined, shown = "";
const bodies = new Map<number, EntityId>(), fruit: EntityId[] = [];

function start(ctx: StepContext): void {
  const { launch } = ctx.input, after = (name: string) => launch.arguments[launch.arguments.indexOf(name) + 1];
  const has = (name: string) => ctx.tick === 0n && launch.arguments.includes(name);
  const port = has("--port") ? Number(after("--port")) : PORT;
  if (ctx.tick === 0n && launch.server) room = Room.open(ctx.net, false, 7, port);
  else if (has("--host") || ctx.actionPressed("host")) room = Room.open(ctx.net, true, 7, port);
  else if (has("--join")) room = Room.join(ctx.net, after("--join") ?? "");
  else if (ctx.actionPressed("join")) room = Room.join(ctx.net, `127.0.0.1:${PORT}`);
}

function put(ctx: StepContext, e: EntityId | undefined, mesh: typeof body, material: typeof cloth, tint: [number, number, number, number]): EntityId {
  if (e !== undefined) return e;
  const made = ctx.spawn();
  ctx.add(made, Transform, {});
  ctx.add(made, MeshInstance, { mesh: ctx.mesh(mesh), material: ctx.material(material), tint });
  return made;
}

defineSystem({
  name: "together", writes: [Transform, MeshInstance],
  run(ctx) {
    if (ctx.tick === 0n) ctx.setAtmosphere({ sky: { zenith: [0.25, 0.45, 0.8] } });
    if (room && (room.over || ctx.actionPressed("leave"))) {
      if (!room.over || ctx.actionPressed("host") || ctx.actionPressed("join")) { room.close(); room = null; }
    }
    if (!room) start(ctx);
    if (room) {
      place = [place[0] + (ctx.action("right") - ctx.action("left")) * SPEED * ctx.dt, place[1] + (ctx.action("down") - ctx.action("up")) * SPEED * ctx.dt];
      room.update(ctx.dt, place);
      if (room.me) room.apples.forEach((a, i) => {
        const name = `${i}/${a.round}`;
        if (asked.has(name) || Math.hypot(a.x - place[0], a.z - place[1]) > REACH) return;
        asked.add(name);
        room!.take(i);
      });
    }
    for (const player of room?.players.values() ?? []) {
      if (!player.here) continue;
      const e = put(ctx, bodies.get(player.id), body, cloth, COLORS[player.id % COLORS.length]!);
      bodies.set(player.id, e);
      const [x, z] = room!.placeOf(player);
      ctx.setTransform(e, { position: [x, 0.75, z] });
    }
    for (const [id, e] of bodies) if (!room?.players.get(id)?.here) { ctx.destroy(e); bodies.delete(id); }
    room?.apples.forEach((a, i) => ctx.setTransform((fruit[i] = put(ctx, fruit[i], apple, red, [1, 1, 1, 1])), { position: [a.x, 0.22, a.z] }));
    if (!room) { fruit.forEach((e) => ctx.destroy(e)); fruit.length = 0; }
    if (room && !room.over && room.players.size) ctx.metric("apples", [...room.players.values()].reduce((sum, p) => sum + p.apples, 0));
    write(ctx);
  },
});

function write(ctx: StepContext): void {
  if (sign === undefined) {
    sign = ctx.spawn();
    ctx.add(sign, Transform, { position: [24 - 360 * ctx.input.width / ctx.input.height, 320, 0] });
    ctx.add(sign, Canvas, {});
  }
  const scores = [...(room?.players.values() ?? [])].map((p) => `${p.id === room!.me ? "You" : `Player ${p.id}`}: ${p.apples}${p.here ? "" : " (away)"}`);
  const text = [room?.status ?? "Picking apples together", ...scores, room && !room.over ? "WASD walk   Esc leave" : "H host a game   J join the one on this computer"].join("\n");
  if (text === shown) return;
  if (ctx.input.launch.server && room && scores.join() !== asServer) console.log((asServer = scores.join()) || room.status);
  ctx.setLabel(sign, { text: (shown = text), size: 22, layers: 2 });
}
let asServer = "";
