/** Finding ways in 3D, by Recast and Detour. README.md beside this package shows how to use it. */
import { definePackage, ext, type ContentNode, type EntityId, type ReadonlyVec3, type SavedPointer, type StepContext, type Vec3 } from "@haniya/engine";
import { Agent } from "./components";

export { Agent, Arrived, Block, Crossing, Ground, Link } from "./components";

export interface MeshSettings {
  /** Of those who walk on it: how far they stay away from walls, */ radius?: number;
  /** how tall they are, */ height?: number;
  /** the highest step they take, */ climb?: number;
  /** and the steepest ground, in radians. */ slope?: number;
  /** How finely the ground is measured, across, */ cell?: number;
  /** and up. */ rise?: number;
  /** Cells along the side of a piece. Pieces are made anew one by one: small ones are quicker, large ones make shorter ways to look through. */ tile?: number;
  /** The longest edge along a wall. */ edge?: number;
  /** How far heights may be off. */ detail?: number;
  /** Islands of fewer cells across are left out. */ smallest?: number;
}
export interface Ask {
  /** The first one without it. */ mesh?: string;
  /** What ground costs, by the name given to nav.filter. */ filter?: string;
  /** How far around a place ground is looked for: across, or across and up. */ reach?: number | readonly [across: number, up: number];
}
export interface Way {
  /** From the start to the end, corner by corner. */
  points: Vec3[];
  /** False when it ends as close as one can get. */
  complete: boolean;
  length: number;
  /** The Links on it, each with the number of the point where it starts. */
  links: { link: EntityId; at: number }[];
  mesh: string;
  filter: string;
  /** For nav.valid. */
  refs: bigint[];
}
export interface WalkerState {
  doing: "idle" | "walking" | "crossing" | "lost";
  /** It cannot get all the way. */ partial: boolean;
  /** It is where it was sent. */ arrived: boolean;
  /** It will look for another way soon. */ asks: boolean;
  /** The next corners of its way, */ corners: Vec3[];
  /** and the ground where it ends. */ goal: Vec3;
}

const nothing = new Float32Array(0);
const reachOf = (ask?: Ask): Float32Array => (ask?.reach === undefined ? nothing : typeof ask.reach === "number" ? Float32Array.of(ask.reach) : Float32Array.from(ask.reach));
const vec = (n: Float32Array, at = 0): Vec3 => [n[at]!, n[at + 1]!, n[at + 2]!];
const num = (v: number | undefined): number => v ?? NaN;
const place = (p: ReadonlyVec3): Float32Array => Float32Array.from(p);
const doings = ["idle", "walking", "crossing", "lost"] as const;
const colors = [[0.2, 0.45, 0.6], [0.3, 0.9, 1], [1, 0.6, 0.2]] as const;

export const nav = {
  /** Makes a mesh for those of one size, or changes it. The ones that name no mesh use the first. With { baked: key } it is what gen.navmesh made. */
  mesh(name: string, settings: MeshSettings | { baked: string | ContentNode } = {}): void {
    const baked = "baked" in settings ? settings.baked : "", s: MeshSettings = "baked" in settings ? {} : settings;
    ext.nav_mesh(name, Float32Array.of(num(s.radius), num(s.height), num(s.climb), num(s.slope), num(s.cell), num(s.rise), num(s.tile), num(s.edge), num(s.detail), num(s.smallest)), typeof baked === "string" ? baked : baked.key);
  },
  /** What ground of each kind costs: nav.filter("guard", { water: 5, lava: Infinity }) walks around water up to five times as long, and never on lava.
      Ground without a name costs 1; less than 1 for others makes ways that are good, but not always the best. */
  filter(name: string, costs: Readonly<Record<string, number>>): void {
    const names = Object.keys(costs);
    ext.nav_filter(name, names.join("\n"), Float32Array.from(names, (n) => costs[n]!));
  },
  /** Ground from triangles that a script made, in the world, such as a piece of terrain. The same name again replaces it. */
  put: (name: string, positions: Float32Array, indices: Uint32Array, { area = "", solid = false }: { area?: string; solid?: boolean } = {}): void => ext.nav_put(name, positions, indices, area, solid),
  /** Ground from side x side heights, row after row along x and from -z to +z, around `at`; NaN is a hole. As physics.putHeights takes them. */
  putHeights: (name: string, heights: Float32Array, side: number, size: readonly [width: number, depth: number], { at = [0, 0, 0], area = "" }: { at?: ReadonlyVec3; area?: string } = {}): void =>
    ext.nav_putHeights(name, heights, side, Float32Array.of(...size, ...at), area),
  /** Takes away what was put. */
  drop: (name: string): boolean => ext.nav_drop(name),
  /** Changes come to the meshes `delay` steps after they were noticed, `pieces` of a mesh at a time, the same on every computer. `ways` is for how many Agents
      a way is looked for in one step; the others wait for the next. `threads` of 0 is half of the processor. */
  configure: (o: { threads?: number; pieces?: number; delay?: number; ways?: number }): void => ext.nav_configure(Float32Array.of(num(o.threads), num(o.pieces), num(o.delay), num(o.ways))),
  /** Makes all pieces that wait before it returns, for example behind a loading screen. What was put or moved in this step is noticed at the start of the next. */
  settle: (): void => ext.nav_settle(),

  /** The way from one place to another; null when there is no ground near one of them. */
  path(from: ReadonlyVec3, to: ReadonlyVec3, ask?: Ask): Way | null {
    const mesh = ask?.mesh ?? "", filter = ask?.filter ?? "";
    const n = ext.nav_path(mesh, filter, reachOf(ask), place(from), place(to));
    if (!n[0]) return null;
    const points: Vec3[] = [], links: Way["links"] = [], on = ext.nav_linksOf();
    let length = 0;
    for (let i = 2; i < n.length; i += 4) {
      const p = vec(n, i), last = points.at(-1);
      if (last) length += Math.hypot(p[0] - last[0], p[1] - last[1], p[2] - last[2]);
      if (n[i + 3]) links.push({ link: on[links.length] as EntityId, at: points.length });
      points.push(p);
    }
    return { points, complete: n[1] === 1, length, links, mesh, filter, refs: Array.from(ext.nav_refs()) };
  },
  /** Whether a way still is one: false as soon as the ground of any part of it was made anew, blocked or taken away. */
  valid: (way: Pick<Way, "mesh" | "filter" | "refs">): boolean => ext.nav_valid(way.mesh, way.filter, BigUint64Array.from(way.refs)),
  /** The ground nearest to a place, and its kind. */
  nearest(at: ReadonlyVec3, ask?: Ask): { point: Vec3; area: string } | null {
    const n = ext.nav_near(ask?.mesh ?? "", ask?.filter ?? "", reachOf(ask), place(at));
    return n.length ? { point: vec(n), area: ext.nav_areaName(n[3]!) } : null;
  },
  /** Walks straight on, seen from above: where that ends, at a wall or at `to`. */
  walkTo(from: ReadonlyVec3, to: ReadonlyVec3, ask?: Ask): { point: Vec3; blocked: boolean; normal: Vec3 } | null {
    const n = ext.nav_ray(ask?.mesh ?? "", ask?.filter ?? "", reachOf(ask), place(from), place(to));
    return n.length ? { blocked: n[0] === 1, point: vec(n, 1), normal: vec(n, 4) } : null;
  },
  /** The nearest place where the ground ends, up to `most` metres away; then its distance is `most`. */
  wall(at: ReadonlyVec3, most = 10, ask?: Ask): { distance: number; point: Vec3; normal: Vec3 } | null {
    const n = ext.nav_wall(ask?.mesh ?? "", ask?.filter ?? "", reachOf(ask), place(at), most);
    return n.length ? { distance: n[0]!, point: vec(n, 1), normal: vec(n, 4) } : null;
  },
  /** A place on the ground by chance: anywhere, or one that can be reached from `around` and is not further than `radius`. */
  random(ctx: StepContext, ask?: Ask & { around?: ReadonlyVec3; radius?: number }): Vec3 | null {
    const n = ext.nav_random(ask?.mesh ?? "", ask?.filter ?? "", reachOf(ask), ctx.random("navigation"), ask?.around ? Float32Array.of(...ask.around, ask.radius ?? 10) : nothing);
    return n.length ? vec(n) : null;
  },

  /** Sends an entity with an Agent somewhere. A system that calls it writes Agent. */
  go: (ctx: StepContext, e: EntityId, target: ReadonlyVec3): void => ctx.set(e, Agent, { target: [...target] as Vec3, going: true }),
  /** It stays where it is. */
  stop: (ctx: StepContext, e: EntityId): void => ctx.set(e, Agent, { going: false }),
  /** What an Agent is doing; null before its first step. */
  agent(e: EntityId): WalkerState | null {
    const n = ext.nav_walker(e);
    if (!n.length) return null;
    const corners: Vec3[] = [];
    for (let i = 4; i < n.length - 3; i += 3) corners.push(vec(n, i));
    return { doing: doings[n[0]!]!, partial: n[1] === 1, arrived: n[2] === 1, asks: n[3] === 1, corners, goal: vec(n, n.length - 3) };
  },
  /** Draws a mesh around a place over captures and the preview: light where the ground ends, orange its links, and with `agents` where those go. */
  draw(ctx: StepContext, { mesh = "", around = [0, 0, 0], radius = 50, agents = true }: { mesh?: string; around?: ReadonlyVec3; radius?: number; agents?: boolean } = {}): void {
    if (!ctx.debug.enabled) return;
    const lines = ext.nav_lines(mesh, Float32Array.of(...around, radius)), up = (n: Float32Array, i: number): Vec3 => [n[i]!, n[i + 1]! + 0.03, n[i + 2]!];
    for (let i = 0; i < lines.length; i += 8) ctx.debug.line(up(lines, i), up(lines, i + 3), { color: colors[lines[i + 6]!]! });
    if (agents)
      for (const e of ext.nav_walkers()) {
        const state = nav.agent(e as EntityId), m = ctx.worldMatrix(e as EntityId);
        let last: Vec3 = [m[12], m[13] + 0.1, m[14]];
        for (const c of state?.corners ?? []) ctx.debug.line(last, (last = [c[0], c[1] + 0.1, c[2]]), { color: [1, 1, 0.3] });
      }
  },
};

interface Question {
  /** What this one is doing. */ entity?: EntityId;
  /** The way between two places. */ path?: Ask & { from: ReadonlyVec3; to: ReadonlyVec3 };
}
definePackage("@haniya/navigation-recast", {
  state(question?: Question) {
    const n = ext.nav_meshes(), names = ext.nav_meshNames().split("\n").slice(0, -1);
    return {
      milliseconds: n[0], agentsMilliseconds: n[1], agents: n[2], waysLookedFor: n[3],
      meshes: Object.fromEntries(names.map((name, i) => [name, { pieces: n[4 + i * 4], polygons: n[5 + i * 4], waiting: n[6 + i * 4], version: n[7 + i * 4] }])),
      ...(question?.entity !== undefined && { agent: nav.agent(question.entity) }),
      ...(question?.path && { path: ((way) => way && { ...way, refs: undefined })(nav.path(question.path.from, question.path.to, question.path)) }),
    };
  },
  capture(_ctx, keep) {
    const state = ext.nav_save();
    return { state, entities: Array.from(ext.nav_linksOf(), (e) => keep(e as EntityId)) };
  },
  restore(_ctx, kept: { state: string; entities: readonly SavedPointer[] }, find) {
    ext.nav_restore(kept.state, BigUint64Array.from(kept.entities, (e) => find(e) ?? 0n));
  },
});
