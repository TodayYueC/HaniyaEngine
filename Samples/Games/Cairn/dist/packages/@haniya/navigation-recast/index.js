import { definePackage, ext } from "@haniya/engine";
import { Agent } from "./components";
import { Agent as Agent2, Arrived, Block, Crossing, Ground, Link } from "./components";
const nothing = new Float32Array(0);
const reachOf = (ask) => ask?.reach === void 0 ? nothing : typeof ask.reach === "number" ? Float32Array.of(ask.reach) : Float32Array.from(ask.reach);
const vec = (n, at = 0) => [n[at], n[at + 1], n[at + 2]];
const num = (v) => v ?? NaN;
const place = (p) => Float32Array.from(p);
const doings = ["idle", "walking", "crossing", "lost"];
const colors = [[0.2, 0.45, 0.6], [0.3, 0.9, 1], [1, 0.6, 0.2]];
const nav = {
  /** Makes a mesh for those of one size, or changes it. The ones that name no mesh use the first. With { baked: key } it is what gen.navmesh made. */
  mesh(name, settings = {}) {
    const baked = "baked" in settings ? settings.baked : "", s = "baked" in settings ? {} : settings;
    ext.nav_mesh(name, Float32Array.of(num(s.radius), num(s.height), num(s.climb), num(s.slope), num(s.cell), num(s.rise), num(s.tile), num(s.edge), num(s.detail), num(s.smallest)), typeof baked === "string" ? baked : baked.key);
  },
  /** What ground of each kind costs: nav.filter("guard", { water: 5, lava: Infinity }) walks around water up to five times as long, and never on lava.
      Ground without a name costs 1; less than 1 for others makes ways that are good, but not always the best. */
  filter(name, costs) {
    const names = Object.keys(costs);
    ext.nav_filter(name, names.join("\n"), Float32Array.from(names, (n) => costs[n]));
  },
  /** Ground from triangles that a script made, in the world, such as a piece of terrain. The same name again replaces it. */
  put: (name, positions, indices, { area = "", solid = false } = {}) => ext.nav_put(name, positions, indices, area, solid),
  /** Ground from side x side heights, row after row along x and from -z to +z, around `at`; NaN is a hole. As physics.putHeights takes them. */
  putHeights: (name, heights, side, size, { at = [0, 0, 0], area = "" } = {}) => ext.nav_putHeights(name, heights, side, Float32Array.of(...size, ...at), area),
  /** Takes away what was put. */
  drop: (name) => ext.nav_drop(name),
  /** Changes come to the meshes `delay` steps after they were noticed, `pieces` of a mesh at a time, the same on every computer. `ways` is for how many Agents
      a way is looked for in one step; the others wait for the next. `threads` of 0 is half of the processor. */
  configure: (o) => ext.nav_configure(Float32Array.of(num(o.threads), num(o.pieces), num(o.delay), num(o.ways))),
  /** Makes all pieces that wait before it returns, for example behind a loading screen. What was put or moved in this step is noticed at the start of the next. */
  settle: () => ext.nav_settle(),
  /** The way from one place to another; null when there is no ground near one of them. */
  path(from, to, ask) {
    const mesh = ask?.mesh ?? "", filter = ask?.filter ?? "";
    const n = ext.nav_path(mesh, filter, reachOf(ask), place(from), place(to));
    if (!n[0]) return null;
    const points = [], links = [], on = ext.nav_linksOf();
    let length = 0;
    for (let i = 2; i < n.length; i += 4) {
      const p = vec(n, i), last = points.at(-1);
      if (last) length += Math.hypot(p[0] - last[0], p[1] - last[1], p[2] - last[2]);
      if (n[i + 3]) links.push({ link: on[links.length], at: points.length });
      points.push(p);
    }
    return { points, complete: n[1] === 1, length, links, mesh, filter, refs: Array.from(ext.nav_refs()) };
  },
  /** Whether a way still is one: false as soon as the ground of any part of it was made anew, blocked or taken away. */
  valid: (way) => ext.nav_valid(way.mesh, way.filter, BigUint64Array.from(way.refs)),
  /** The ground nearest to a place, and its kind. */
  nearest(at, ask) {
    const n = ext.nav_near(ask?.mesh ?? "", ask?.filter ?? "", reachOf(ask), place(at));
    return n.length ? { point: vec(n), area: ext.nav_areaName(n[3]) } : null;
  },
  /** Walks straight on, seen from above: where that ends, at a wall or at `to`. */
  walkTo(from, to, ask) {
    const n = ext.nav_ray(ask?.mesh ?? "", ask?.filter ?? "", reachOf(ask), place(from), place(to));
    return n.length ? { blocked: n[0] === 1, point: vec(n, 1), normal: vec(n, 4) } : null;
  },
  /** The nearest place where the ground ends, up to `most` metres away; then its distance is `most`. */
  wall(at, most = 10, ask) {
    const n = ext.nav_wall(ask?.mesh ?? "", ask?.filter ?? "", reachOf(ask), place(at), most);
    return n.length ? { distance: n[0], point: vec(n, 1), normal: vec(n, 4) } : null;
  },
  /** A place on the ground by chance: anywhere, or one that can be reached from `around` and is not further than `radius`. */
  random(ctx, ask) {
    const n = ext.nav_random(ask?.mesh ?? "", ask?.filter ?? "", reachOf(ask), ctx.random("navigation"), ask?.around ? Float32Array.of(...ask.around, ask.radius ?? 10) : nothing);
    return n.length ? vec(n) : null;
  },
  /** Sends an entity with an Agent somewhere. A system that calls it writes Agent. */
  go: (ctx, e, target) => ctx.set(e, Agent, { target: [...target], going: true }),
  /** It stays where it is. */
  stop: (ctx, e) => ctx.set(e, Agent, { going: false }),
  /** What an Agent is doing; null before its first step. */
  agent(e) {
    const n = ext.nav_walker(e);
    if (!n.length) return null;
    const corners = [];
    for (let i = 4; i < n.length - 3; i += 3) corners.push(vec(n, i));
    return { doing: doings[n[0]], partial: n[1] === 1, arrived: n[2] === 1, asks: n[3] === 1, corners, goal: vec(n, n.length - 3) };
  },
  /** Draws a mesh around a place over captures and the preview: light where the ground ends, orange its links, and with `agents` where those go. */
  draw(ctx, { mesh = "", around = [0, 0, 0], radius = 50, agents = true } = {}) {
    if (!ctx.debug.enabled) return;
    const lines = ext.nav_lines(mesh, Float32Array.of(...around, radius)), up = (n, i) => [n[i], n[i + 1] + 0.03, n[i + 2]];
    for (let i = 0; i < lines.length; i += 8) ctx.debug.line(up(lines, i), up(lines, i + 3), { color: colors[lines[i + 6]] });
    if (agents)
      for (const e of ext.nav_walkers()) {
        const state = nav.agent(e), m = ctx.worldMatrix(e);
        let last = [m[12], m[13] + 0.1, m[14]];
        for (const c of state?.corners ?? []) ctx.debug.line(last, last = [c[0], c[1] + 0.1, c[2]], { color: [1, 1, 0.3] });
      }
  }
};
definePackage("@haniya/navigation-recast", {
  state(question) {
    const n = ext.nav_meshes(), names = ext.nav_meshNames().split("\n").slice(0, -1);
    return {
      milliseconds: n[0],
      agentsMilliseconds: n[1],
      agents: n[2],
      waysLookedFor: n[3],
      meshes: Object.fromEntries(names.map((name, i) => [name, { pieces: n[4 + i * 4], polygons: n[5 + i * 4], waiting: n[6 + i * 4], version: n[7 + i * 4] }])),
      ...question?.entity !== void 0 && { agent: nav.agent(question.entity) },
      ...question?.path && { path: ((way) => way && { ...way, refs: void 0 })(nav.path(question.path.from, question.path.to, question.path)) }
    };
  },
  capture(_ctx, keep) {
    const state = ext.nav_save();
    return { state, entities: Array.from(ext.nav_linksOf(), (e) => keep(e)) };
  },
  restore(_ctx, kept, find) {
    ext.nav_restore(kept.state, BigUint64Array.from(kept.entities, (e) => find(e) ?? 0n));
  }
});
export {
  Agent2 as Agent,
  Arrived,
  Block,
  Crossing,
  Ground,
  Link,
  nav
};
