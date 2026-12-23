import { Quat, SeededRng, asset, defineAsset, gen, geometry, type ContentNode, type EntityId, type Mesh, type StepContext, type Vec3, MeshInstance } from "@haniya/engine";
import * as build from "./buildings";
import { paint } from "./color";
import { looks, type Look } from "./look";
import { props } from "./assets";
import { AREA, DOCK, LIGHTHOUSE, ROCKS, groundMesh, height, noise, seaMesh, slope } from "./terrain";
import { Dress, Floating, Gull, Layer } from "./world";

const shape = (key: string, mesh: () => Mesh) => defineAsset(key, () => gen.mesh(mesh()));

const WALLS = [paint.cream, paint.peach, paint.mint, paint.sky, paint.rose, paint.straw];
const ROOFS = [paint.coral, paint.slate, paint.brick, paint.teal];
const houses = Array.from({ length: 7 }, (_, i) => {
  const parts = build.house(41 + i * 7, WALLS[i % WALLS.length], ROOFS[(i * 3) % ROOFS.length], i < 2);
  return { solid: shape(`house${i}`, () => parts.solid), glass: shape(`house${i}.windows`, () => parts.glass) };
});
const tower = build.lighthouse(), post = build.lampPost(), bird = build.gull();
const mesh = {
  ground: shape("ground", groundMesh), sea: shape("sea", seaMesh),
  tower: shape("lighthouse", () => tower.solid), towerGlass: shape("lighthouse.windows", () => tower.glass), towerLamp: shape("lighthouse.lamp", () => tower.lamp),
  beam: shape("lighthouse.beam", () => build.beam(70)),
  post: shape("lamppost", () => post.solid), postGlass: shape("lamppost.glass", () => post.glass),
  northPier: shape("pier.village", () => build.pier(17, 2.6, 3)), eastPier: shape("pier.lighthouse", () => build.pier(14, 2.4, 8)),
  pines: [1, 2, 3].map(i => shape(`pine${i}`, () => build.pine(i))),
  trees: [[paint.leaf, paint.moss], ["#c9784a", "#d99a4e"], [paint.blossom, "#f2b6bd"]].map((tones, i) => shape(`tree${i}`, () => build.tree(20 + i, tones))),
  rocks: [1, 2, 3, 4].map(i => shape(`rock${i}`, () => build.rock(i * 13))),
  grass: [undefined, undefined, paint.white, paint.straw, paint.blossom].map((flower, i) => shape(`grass${i}`, () => build.grass(60 + i, 26, flower))),
  gullBody: shape("gull", () => bird.body), gullWing: shape("gull.wing", () => bird.wing),
  sign: shape("sign", () => geometry.panel({ width: 2.1, height: 1.05 })), towerSign: shape("sign.pier", () => geometry.panel({ width: 2.2, height: 1.375 })),
  banner: shape("banner", () => geometry.panel({ width: 6.4, height: 1.4 })),
  board: shape("sign.board", () => geometry.box({ width: 2.24, height: 1.19, depth: 0.09 })),
};
interface Put { position?: Vec3; yaw?: number; scale?: number | Vec3; rotation?: [number, number, number, number]; shadow?: boolean; tint?: [number, number, number, number]; pickable?: boolean; }
/** One thing with a material of look.ts. */
export function put(ctx: StepContext, member: string, node: ContentNode, look: Look, at: Put = {}): EntityId {
  const id = ctx.spawn({ member }), s = at.scale ?? 1;
  ctx.setTransform(id, { position: at.position ?? [0, 0, 0], rotation: at.rotation ?? Quat.fromAxisAngle([0, 1, 0], at.yaw ?? 0), scale: typeof s === "number" ? [s, s, s] : s });
  ctx.add(id, MeshInstance, { mesh: ctx.mesh(node), material: looks(ctx)[look], castShadows: at.shadow ?? true, tint: at.tint ?? [1, 1, 1, 1], layers: Layer.World, pickable: at.pickable ?? true });
  ctx.add(id, Dress, { look });
  return id;
}

/** First z from `from` northwards where the ground is that high. */
const shore = (x: number, from: number, up: number) => { let z = from; while (height(x, z) < up && z > -120) z -= 0.25; return z; };
export const VILLAGE_PIER: Vec3 = [-9, 0.95, shore(-9, -20, 0.9) - 0.6];
/** Where things of the village stand: x, how high above the sea to look for ground, which house. */
const PLOTS: readonly (readonly [number, number, number])[] = [
  [-1.5, 1.7, 0], [-17.5, 1.7, 1], [6.5, 1.8, 2], [-26, 1.9, 3], [15, 1.9, 4],
  [-11, 4.0, 5], [2.5, 4.2, 6], [-21, 4.2, 2], [11, 4.3, 3], [-31.5, 4.4, 4], [21, 4.1, 5],
  [-5, 6.7, 3], [-16, 6.8, 6], [7, 6.9, 4], [-27, 6.8, 5], [16, 6.6, 6],
];

/** Lines of flags between houses, made where the houses are. */
const flags = shape("bunting", () => geometry.merge([
  build.bunting([-1.5, height(-1.5, shore(-1.5, -24, 1.7)) + 5.2, shore(-1.5, -24, 1.7) - 0.6], [6.5, height(6.5, shore(6.5, -24, 1.8)) + 4.4, shore(6.5, -24, 1.8) - 0.6], 1, 14),
  build.bunting([VILLAGE_PIER[0] + 3.35, 5.9, VILLAGE_PIER[2] + 0.6], [-1.5, height(-1.5, shore(-1.5, -24, 1.7)) + 5.2, shore(-1.5, -24, 1.7) - 0.6], 0.8, 10),
  build.bunting([VILLAGE_PIER[0] - 3.35, 5.9, VILLAGE_PIER[2] + 0.6], [-17.5, height(-17.5, shore(-17.5, -24, 1.7)) + 5.2, shore(-17.5, -24, 1.7) - 0.6], 0.9, 11),
]));

/** Puts everything where it belongs. The beams of the lighthouse hang on `beams`, which turns. */
export function buildBay(ctx: StepContext, beams: EntityId): void {
  const rng = new SeededRng("lantern bay"), taken: [number, number, number][] = [[LIGHTHOUSE[0], LIGHTHOUSE[2], 7]];
  const free = (x: number, z: number, r: number) => taken.every(([a, b, c]) => Math.hypot(a - x, b - z) > c + r);
  put(ctx, "ground", mesh.ground, "ground", { shadow: true });
  put(ctx, "sea", mesh.sea, "water", { shadow: false });

  const lampAt = (member: string, x: number, y: number, z: number, yaw: number) => {
    put(ctx, member, mesh.post, "solid", { position: [x, y, z], yaw });
    put(ctx, `${member}.glass`, mesh.postGlass, "glass", { position: [x, y, z], yaw, shadow: false });
  };
  const signAt = (member: string, node: ContentNode, look: Look, position: Vec3, yaw: number, pitch = 0) => {
    const turned = Quat.multiply(Quat.fromAxisAngle([0, 1, 0], yaw), Quat.fromAxisAngle([1, 0, 0], pitch));
    put(ctx, member, node, look, { position, rotation: turned, shadow: false });
  };
  for (const [i, [x, up, which]] of PLOTS.entries()) {
    const z = shore(x, -24, up) - 3.2, y = height(x, z + 1.2), yaw = i < 2 ? 0 : rng.float(-0.16, 0.16);
    put(ctx, `house${i}`, houses[which].solid, "solid", { position: [x, y, z], yaw });
    put(ctx, `house${i}.windows`, houses[which].glass, "glass", { position: [x, y, z], yaw, shadow: false });
    taken.push([x, z, 4.6]);
    if (i < 2) {
      put(ctx, `sign${i}.board`, mesh.board, "timber", { position: [x, y + 3.5, z + 2.75], rotation: Quat.fromAxisAngle([1, 0, 0], 0.12) });
      signAt(i ? "sign.tea" : "sign.fish", mesh.sign, i ? "tea" : "fish", [x, y + 3.5, z + 2.81], 0, 0.12);
    }
  }
  // The village pier with the banner of the festival, lamps and cargo.
  const [px, py, pz] = VILLAGE_PIER;
  put(ctx, "pier.village", mesh.northPier, "solid", { position: VILLAGE_PIER });
  taken.push([px, pz, 3], [px, pz - 4, 3]);
  for (const side of [-1, 1]) put(ctx, "banner.post", mesh.post, "solid", { position: [px + side * 3.35, py - 0.6, pz + 0.6], scale: [1.5, 1.75, 1.5], yaw: side > 0 ? Math.PI : 0 });
  put(ctx, "banner", mesh.banner, "banner", { position: [px, py + 4.1, pz + 0.62] });
  for (const [i, z] of [5.2, 10.4, 15.6].entries()) lampAt(`pier.lamp${i}`, px + (i % 2 ? -1.35 : 1.35), py, pz + z, i % 2 ? Math.PI : 0);
  const cargo: [number, number, number, number, keyof typeof props][] = [[-0.7, 0.06, 12.9, 0.3, "crate"], [-0.65, 0.76, 12.9, 0.9, "crate"], [0.75, 0.06, 13.6, 0, "barrel"], [0.8, 0.06, 8.2, 0.5, "barrel"], [0.35, 0.06, 7.5, 1.2, "crate"], [-0.8, 0.06, 6.4, 2, "barrel"]];
  for (const [i, [x, y, z, yaw, what]] of cargo.entries())
    ctx.spawnModel(props[what], { member: `${what}${i}`, position: [px + x, py + y, pz + z], rotation: Quat.fromAxisAngle([0, 1, 0], yaw), layers: Layer.World });

  put(ctx, "lighthouse", mesh.tower, "solid", { position: LIGHTHOUSE });
  put(ctx, "lighthouse.windows", mesh.towerGlass, "glass", { position: LIGHTHOUSE, shadow: false });
  put(ctx, "lighthouse.lamp", mesh.towerLamp, "lamp", { position: LIGHTHOUSE, shadow: false });
  // The lighthouse pier runs from its end in the west to the land.
  put(ctx, "pier.lighthouse", mesh.eastPier, "solid", { position: [DOCK[0] + 1.4, 0.95, DOCK[2]], yaw: Math.PI / 2 });
  lampAt("dock.lamp0", DOCK[0] + 1.8, 0.95, DOCK[2] + 1.2, Math.PI);
  lampAt("dock.lamp1", DOCK[0] + 9, 0.95, DOCK[2] - 1.2, Math.PI / 2);
  put(ctx, "sign.pier.board", mesh.board, "timber", { position: [DOCK[0] + 1.75, 2.75, DOCK[2] - 0.2], yaw: -Math.PI / 2, scale: [1.02, 1.23, 1] });
  signAt("sign.pier", mesh.towerSign, "pier", [DOCK[0] + 1.68, 2.75, DOCK[2] - 0.2], -Math.PI / 2);
  for (const side of [-1, 1]) put(ctx, "sign.pier.post", mesh.post, "solid", { position: [DOCK[0] + 1.85, 0.9, DOCK[2] - 0.2 + side * 0.95], scale: [1, 0.72, 0.05], shadow: false });

  for (const [i, [x, z, r]] of ROCKS.entries()) {
    put(ctx, `rock${i}`, mesh.rocks[i % 4], "stone", { position: [x, -0.35, z], yaw: rng.float(0, 6), scale: [r, r * rng.float(0.75, 1.15), r] });
    put(ctx, `rock${i}.side`, mesh.rocks[(i + 1) % 4], "stone", { position: [x + r * 0.8, -0.35, z + r * 0.35], yaw: rng.float(0, 6), scale: r * 0.5 });
  }
  const half = AREA / 2 - 12;
  for (let i = 0, planted = 0; i < 6000 && planted < 190; i++) {
    const x = rng.float(-half, half), z = rng.float(-half, 70), h = height(x, z);
    if (h < 2.2 || h > 26 || slope(x, z) > 0.75 || !free(x, z, 1.5) || noise(x * 0.05, z * 0.05 + 7) < 0.42 - h * 0.012) continue;
    const broad = h < 9 && rng.bool(0.55), kind = broad ? mesh.trees[rng.bool(0.6) ? 0 : rng.int(1, 2)] : rng.pick(mesh.pines);
    put(ctx, broad ? "tree" : "pine", kind, "tree", { position: [x, h - 0.15, z], yaw: rng.float(0, 6.28), scale: rng.float(0.8, 1.5) * (h > 9 ? 1.35 : 1) });
    taken.push([x, z, 1.4]);
    planted++;
  }
  for (let i = 0, laid = 0; i < 3000 && laid < 70; i++) {
    const x = rng.float(-70, 75), z = rng.float(-75, 64), h = height(x, z);
    if (h < 0.05 || h > 14 || !free(x, z, 0.6)) continue;
    put(ctx, "stone", rng.pick(mesh.rocks), "stone", { position: [x, h - 0.05, z], yaw: rng.float(0, 6), scale: rng.float(0.2, 0.75) });
    laid++;
  }
  for (let i = 0, grown = 0; i < 24000 && grown < 1500; i++) {
    const x = rng.float(-62, 75), z = rng.float(-72, 64), h = height(x, z), near = z > -62 || h < 8;
    if (h < 1.25 || h > 13 || !near || slope(x, z) > 0.55 || !free(x, z, -0.4)) continue;
    const kind = rng.bool(0.62) ? rng.int(0, 1) : rng.int(2, 4), dry = rng.float(0.85, 1.12);
    put(ctx, "grass", mesh.grass[kind], "grass", { position: [x, h - 0.03, z], yaw: rng.float(0, 6.28), scale: rng.float(0.9, 1.45), shadow: false, tint: [dry, 1, dry, 1] });
    grown++;
  }
  put(ctx, "bunting", flags, "cloth", { shadow: false });
  // Boats at rest beside the pier.
  for (const [i, [x, z, yaw, size]] of ([[px + 3.1, pz + 8.5, 0.15, 0.92], [px - 3.2, pz + 11.5, 3.0, 1], [DOCK[0] + 8, DOCK[2] + 3, 1.75, 0.95]] as const).entries()) {
    const moored = ctx.spawnModel(props.boat, { member: `moored${i}`, position: [x, 0, z], scale: [size, size, size], layers: Layer.World });
    ctx.add(moored.root, Floating, { height: 0.12, yaw });
  }
  for (let i = 0; i < 6; i++) {
    const gull = put(ctx, "gull", mesh.gullBody, "solid"), about = { radius: rng.float(12, 34), height: rng.float(11, 19), speed: rng.float(0.16, 0.3) * (i % 2 ? -1 : 1), phase: rng.float(0, 6.28) };
    ctx.add(gull, Gull, about);
    for (const side of [-1, 1]) {
      const wing = put(ctx, "gull.wing", mesh.gullWing, "solid", { rotation: side < 0 ? Quat.fromAxisAngle([0, 0, 1], Math.PI) : [0, 0, 0, 1] });
      ctx.setParent(wing, gull);
      ctx.add(wing, Gull, { ...about, side });
    }
  }
  for (const i of [0, 1]) ctx.setParent(put(ctx, `beam${i}`, mesh.beam, "beam", { yaw: i * Math.PI, shadow: false, scale: 0, pickable: false }), beams);
}
