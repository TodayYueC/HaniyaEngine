// A yard with a wall and a door, water, a roof that only a ladder and a jump lead to, a bridge that comes and goes, hills made while the game runs, a
// crowd, and one that the physics moves.
import { MeshInstance, Quat, Transform, defineAsset, defineComponent, defineScene, defineSystem, gen, str, type EntityId, type KeyName, type StepContext, type Vec3, type WorldState } from "@haniya/engine";
import { Agent, Arrived, Block, Crossing, Ground, Link, nav, type Way } from "@haniya/navigation-recast";
import { Body, Character, Collider } from "@haniya/physics-jolt";

const paint = (r: number, g: number, b: number) => ({ baseColor: [r, g, b, 1] as [number, number, number, number], roughness: 0.9 });
const box = (width: number, height: number, depth: number) => gen.box({ width, height, depth });
const body = defineAsset("body", () => gen.capsule({ radius: 0.3, height: 1.1 }));
/** "crowd", or "one" that goes where the keys send it. */
const Role = defineComponent("Role", { is: str() });

defineScene("main", (s) => {
  s.add("yard", { mesh: box(40, 1, 40), material: paint(0.3, 0.35, 0.28), position: [0, -0.5, 0] }).with(Ground).with(Collider);
  for (const side of [-1, 1]) s.add(side < 0 ? "left" : "right", { mesh: box(18.5, 3, 0.5), material: paint(0.6, 0.55, 0.45), position: [side * 10.75, 1.5, 0] }).with(Ground).with(Collider);
  s.add("door", { mesh: box(3, 2.6, 0.3), material: paint(0.45, 0.25, 0.12), position: [0, 1.3, -20] }).with(Block, { size: [3, 2.6, 0.5] });
  s.add("pond", { mesh: box(8, 0.05, 6), material: paint(0.15, 0.35, 0.6), position: [-10, 0.01, 10] }).with(Block, { size: [8, 1, 6], area: "water" });
  s.add("house", { mesh: box(6, 3, 6), material: paint(0.5, 0.3, 0.25), position: [12, 1.5, 12] }).with(Ground).with(Collider);
  s.add("ladder", { mesh: box(0.6, 3.4, 0.1), material: paint(0.7, 0.6, 0.3), position: [12, 1.7, 8.7] }).with(Link, { from: [0, -1.7, -0.5], to: [0, 1.3, 0.9], both: true });
  s.add("island", { mesh: box(10, 1, 10), material: paint(0.35, 0.32, 0.25), position: [40, -0.5, 0] }).with(Ground);
  s.add("sun", { light: { kind: "directional", intensity: 2.5, castShadows: true }, rotation: Quat.fromEuler(-0.9, 0.6, 0) });
  s.add("eye", { lens: { fovY: 0.8 }, position: [2, 34, 34], rotation: Quat.fromEuler(-0.8, 0, 0) });
});

nav.mesh("people", { radius: 0.35, height: 1.6 });
nav.mesh("giants", { radius: 1.2, height: 3.5, cell: 0.3 });
nav.filter("dry", { water: Infinity });
nav.filter("shy", { water: 10 });

const named = (ctx: StepContext, name: string): EntityId => ctx.sceneObject("main", name)!;
const round = (v: unknown): unknown => JSON.parse(JSON.stringify(v, (_, n) => (typeof n === "bigint" ? `${n}` : typeof n === "number" ? Math.round(n * 100) / 100 : n)));
let clock = 0, then = 0, kept: WorldState | undefined, known: Way | null = null, reading: ReturnType<StepContext["files"]["readText"]> | undefined;
const say = (word: string, what: unknown) => console.log(`told ${JSON.stringify({ tick: clock, [word]: round(what) })}`);
function those(ctx: StepContext, is: string): EntityId[] {
  const out: EntityId[] = [];
  ctx.query([Role], ({ entities }) => { for (const e of entities) if (ctx.get(e as EntityId, Role)!.is === is) out.push(e as EntityId); });
  return out;
}

function person(ctx: StepContext, is: string, at: Vec3, more = {}): EntityId {
  const e = ctx.spawn();
  ctx.add(e, Transform, { position: at }), ctx.spawnModel(body, { parent: e, position: [0, 0.85, 0] });
  ctx.add(e, Agent, more), ctx.add(e, Role, { is });
  return e;
}

defineSystem({
  name: "play", reads: [MeshInstance, Crossing, Arrived], writes: [Transform, Agent, Ground, Block, Link, Collider, Body, Character, Role],
  run(ctx) {
    ++clock;
    const key = (k: string) => ctx.input.keyPressed(`Key${k}` as KeyName), one = () => those(ctx, "one")[0]!;
    if (ctx.tick === 0n) {
      const short = (way: Way | null) => way && { points: way.points, complete: way.complete, length: way.length };
      say("across", short(nav.path([0, 0, 10], [0, 0, -10])));
      say("giants", short(nav.path([0, 0, 10], [0, 0, -10], { mesh: "giants" })));
      say("water", { plain: nav.path([-10, 0, 15], [-10, 0, 5])!.length, shy: nav.path([-10, 0, 15], [-10, 0, 5], { filter: "shy" })!.length, kind: nav.nearest([-10, 0, 10])!.area, dry: nav.nearest([-10, 0, 10], { filter: "dry", reach: 1 }) });
      const up = nav.path([5, 0, 5], [12, 3, 12])!;
      say("roof", { ...short(up), links: up.links.map((l) => [l.link === named(ctx, "ladder"), l.at]) });
      say("island", { near: nav.path([10, 0, -10], [40, 0, 0]), reached: nav.path([10, 0, -10], [40, 0, 0])!.complete });
      say("nowhere", [nav.path([0, 0, 10], [100, 0, 100]), nav.nearest([0, 50, 0]), nav.nearest([100, 0, 0])]);
      say("ray", [nav.walkTo([5, 0, 5], [5, 0, -5]), nav.walkTo([5, 0, 5], [5, 0, 8])]);
      say("wall", nav.wall([5, 0, 2]));
      const spots = Array.from({ length: 50 }, () => nav.random(ctx, { around: [5, 0, 10], radius: 4 })!);
      say("random", { far: Math.max(...spots.map((p) => Math.hypot(p[0] - 5, p[2] - 10))), different: new Set(spots.map((p) => p.join())).size, any: nav.random(ctx) !== null });
    }
    if (key("D")) ctx.setTransform(named(ctx, "door"), { position: [0, 1.3, 0] }), (known = nav.path([0, 0, 10], [0, 0, -10]));
    if (key("F")) ctx.setTransform(named(ctx, "door"), { position: [0, 1.3, -20] });
    if (key("B")) nav.put("bridge", Float32Array.of(19, 0, -2, 19, 0, 2, 36, 0, 2, 36, 0, -2), Uint32Array.of(0, 1, 2, 0, 2, 3));
    if (key("N")) say("dropped", nav.drop("bridge"));
    if (key("H")) {
      const side = 33, heights = Float32Array.from({ length: side * side }, (_, i) => 1.5 + 1.5 * Math.sin((i % side) * 0.35) * Math.cos(Math.floor(i / side) * 0.3));
      nav.putHeights("hills", heights, side, [32, 32], { at: [-60, 0, 0] });
    }
    if (key("P")) {
      const way = nav.path([10, 0, -10], [40, 0, 0]), door = nav.path([0, 0, 10], [0, 0, -10]), hill = nav.path([-70, 1, -10], [-50, 1, 10]);
      say("now", { bridge: way?.complete, door: door?.complete, known: known && nav.valid(known), hill: hill && [hill.complete, hill.points.length, hill.length], wait: nav.agent(those(ctx, "crowd")[0] ?? one())?.doing });
      known = way?.complete ? way : door;
    }
    if (key("G")) for (let i = 0; i < 40; ++i) person(ctx, "crowd", [(i % 8) * 0.9 - 3.2, 0, 6 + Math.floor(i / 8) * 0.9]);
    if (key("W")) for (const e of those(ctx, "crowd")) nav.go(ctx, e, [0, 0, -9]);
    if (key("R")) person(ctx, "one", [8, 0, 4]);
    if (key("T")) nav.go(ctx, one(), [12, 3, 12]);
    if (key("Y")) nav.go(ctx, one(), [40, 0, 0]);
    if (key("E")) ctx.add(person(ctx, "one", [-5, 0, 5], { moves: false, turns: 0 }), Character, { height: 1.7, radius: 0.3 });
    if (key("U")) nav.go(ctx, one(), [-5, 0, -6]);
    ctx.query([Agent, Character], ({ entities }) => {
      for (const e of entities as unknown as EntityId[]) {
        const way = ctx.get(e, Agent)!.velocity, now = ctx.get(e, Character)!.velocity;
        ctx.set(e, Character, { velocity: [way[0], now[1], way[2]] });
      }
    });
    if (key("Z")) nav.go(ctx, one(), [0, 0, 300]);
    if (key("A")) say("agent", { ...nav.agent(one()), at: ctx.get(one(), Transform)!.position });
    if (key("C")) then = clock - 1, kept = ctx.capture([Transform], [Transform, Agent, Ground, Block, Link, Collider, Character, Role], { packages: true });
    if (key("S")) ctx.files.write("state.json", JSON.stringify({ then, kept }));
    if (key("O")) reading = ctx.files.readText("state.json");
    if (reading?.state === "done") ({ then, kept } = JSON.parse(reading.value)), (reading = undefined), (clock = then), ctx.restore(kept!, { replace: [Transform] });
    if (key("V")) (clock = then), ctx.restore(kept!, { replace: [Transform] });
    for (const e of ctx.events(Arrived)) say("arrived", { reached: e.reached, at: ctx.get(e.entity, Transform)?.position });
    for (const e of ctx.events(Crossing)) say("crossing", { ladder: e.link === named(ctx, "ladder"), from: e.from, to: e.to, seconds: e.seconds });
    if (ctx.input.keyDown("KeyQ")) nav.draw(ctx);
  },
});
// Where everybody is, to the last bit, for comparing.
defineSystem({
  name: "trace", phase: "Publish", reads: [Transform, Agent],
  run(ctx) {
    if (!ctx.input.keyDown("KeyL")) return;
    const at: string[] = [];
    ctx.query([Agent, Transform], ({ entities }) => { for (const e of entities as unknown as EntityId[]) at.push([...ctx.get(e, Transform)!.position, ...ctx.get(e, Transform)!.rotation, ...ctx.get(e, Agent)!.velocity].join()); });
    console.log(`trace ${clock} ${at.sort().join("/")}|${nav.path([0, 0, 10], [0, 0, -10])!.points.join()}`);
  },
});
