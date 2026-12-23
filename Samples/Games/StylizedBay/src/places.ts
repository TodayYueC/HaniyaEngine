import { MeshInstance, Quat, SeededRng, defineAsset, defineScene, gen, geometry, type ContentNode, type EntityId, type LightData, type Mesh, type StaticObject, type StepContext, type Vec3 } from "@haniya/engine";
import * as build from "./buildings";
import { paint } from "./color";
import { looks, type Look } from "./look";
import { props } from "./assets";
import { AREA, DOCK, LIGHTHOUSE, ROCKS, groundMesh, height, noise, seaMesh, slope } from "./terrain";
import { Floating, Gull } from "./world";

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
interface Put { position?: Vec3; yaw?: number; scale?: number | Vec3; rotation?: [number, number, number, number]; shadow?: boolean; tint?: [number, number, number, number]; }
const turned = (yaw: number, pitch = 0) => Quat.multiply(Quat.fromAxisAngle([0, 1, 0], yaw), Quat.fromAxisAngle([1, 0, 0], pitch));
/** One thing with a material of look.ts. */
const place = (under: StaticObject, name: string, mesh: ContentNode, look: Look, { yaw = 0, rotation = turned(yaw), shadow = true, ...at }: Put = {}) =>
  under.add(name, { mesh, material: looks[look], rotation, castShadows: shadow, ...at });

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

/** The whole bay. The build runs this once; the game loads what it placed, and every object can be moved or dressed by hand. */
export const bay = defineScene("bay", scene => {
  const rng = new SeededRng("lantern bay"), taken: [number, number, number][] = [[LIGHTHOUSE[0], LIGHTHOUSE[2], 7]];
  const free = (x: number, z: number, r: number) => taken.every(([a, b, c]) => Math.hypot(a - x, b - z) > c + r);
  place(scene, "ground", mesh.ground, "ground");
  place(scene, "sea", mesh.sea, "water", { shadow: false });

  const lampAt = (under: StaticObject, name: string, position: Vec3, yaw: number) =>
    place(place(under, name, mesh.post, "solid", { position, yaw }), "glass", mesh.postGlass, "glass", { shadow: false });
  const village = scene.add("village");
  for (const [i, [x, up, which]] of PLOTS.entries()) {
    const z = shore(x, -24, up) - 3.2, y = height(x, z + 1.2), yaw = i < 2 ? 0 : rng.float(-0.16, 0.16);
    const house = place(village, `house${i}`, houses[which].solid, "solid", { position: [x, y, z], yaw });
    place(house, "windows", houses[which].glass, "glass", { shadow: false });
    taken.push([x, z, 4.6]);
    if (i < 2) {
      place(house, "board", mesh.board, "timber", { position: [0, 3.5, 2.75], rotation: turned(0, 0.12) });
      place(house, "sign", mesh.sign, i ? "tea" : "fish", { position: [0, 3.5, 2.81], rotation: turned(0, 0.12), shadow: false });
    }
  }
  place(village, "bunting", flags, "cloth", { shadow: false });

  // The village pier with the banner of the festival, lamps and cargo.
  const [px, py, pz] = VILLAGE_PIER;
  const pier = scene.add("pier", { position: VILLAGE_PIER });
  place(pier, "planks", mesh.northPier, "solid");
  taken.push([px, pz, 3], [px, pz - 4, 3]);
  for (const side of [-1, 1]) place(pier, side < 0 ? "banner.left" : "banner.right", mesh.post, "solid", { position: [side * 3.35, -0.6, 0.6], scale: [1.5, 1.75, 1.5], yaw: side > 0 ? Math.PI : 0 });
  place(pier, "banner", mesh.banner, "banner", { position: [0, 4.1, 0.62] });
  for (const [i, z] of [5.2, 10.4, 15.6].entries()) lampAt(pier, `lamp${i}`, [i % 2 ? -1.35 : 1.35, 0, z], i % 2 ? Math.PI : 0);
  const cargo: [number, number, number, number, keyof typeof props][] = [[-0.7, 0.06, 12.9, 0.3, "crate"], [-0.65, 0.76, 12.9, 0.9, "crate"], [0.75, 0.06, 13.6, 0, "barrel"], [0.8, 0.06, 8.2, 0.5, "barrel"], [0.35, 0.06, 7.5, 1.2, "crate"], [-0.8, 0.06, 6.4, 2, "barrel"]];
  for (const [i, [x, y, z, yaw, what]] of cargo.entries()) pier.add(`${what}${i}`, { model: props[what], position: [x, y, z], rotation: turned(yaw) });

  const tower = place(scene, "lighthouse", mesh.tower, "solid", { position: LIGHTHOUSE });
  place(tower, "windows", mesh.towerGlass, "glass", { shadow: false });
  place(tower, "lamp", mesh.towerLamp, "lamp", { shadow: false });
  // The lighthouse pier runs from its end in the west to the land.
  const dock = scene.add("dock", { position: [DOCK[0], 0, DOCK[2]] });
  place(dock, "planks", mesh.eastPier, "solid", { position: [1.4, 0.95, 0], yaw: Math.PI / 2 });
  lampAt(dock, "lamp0", [1.8, 0.95, 1.2], Math.PI);
  lampAt(dock, "lamp1", [9, 0.95, -1.2], Math.PI / 2);
  place(dock, "board", mesh.board, "timber", { position: [1.75, 2.75, -0.2], yaw: -Math.PI / 2, scale: [1.02, 1.23, 1] });
  place(dock, "sign", mesh.towerSign, "pier", { position: [1.68, 2.75, -0.2], yaw: -Math.PI / 2, shadow: false });
  for (const side of [-1, 1]) place(dock, "sign.post", mesh.post, "solid", { position: [1.85, 0.9, -0.2 + side * 0.95], scale: [1, 0.72, 0.05], shadow: false });
  const glow: LightData = { kind: "point", color: [1, 0.7, 0.36], intensity: 1.5, range: 9 };
  for (const [i, position] of ([[0.7, 2.3, 5.2], [-0.7, 2.3, 10.4], [0.7, 2.3, 15.6]] as const).entries()) pier.add(`light${i}`, { position, light: glow });
  for (const [i, position] of ([[1.2, 3.2, 1.2], [9, 3.2, -0.6]] as const).entries()) dock.add(`light${i}`, { position, light: glow });

  const rocks = scene.add("rocks");
  for (const [i, [x, z, r]] of ROCKS.entries()) {
    place(rocks, `rock${i}`, mesh.rocks[i % 4], "stone", { position: [x, -0.35, z], yaw: rng.float(0, 6), scale: [r, r * rng.float(0.75, 1.15), r] });
    place(rocks, `rock${i}.side`, mesh.rocks[(i + 1) % 4], "stone", { position: [x + r * 0.8, -0.35, z + r * 0.35], yaw: rng.float(0, 6), scale: r * 0.5 });
  }
  const half = AREA / 2 - 12, wood = scene.add("wood"), meadow = scene.add("meadow");
  for (let i = 0, planted = 0; i < 6000 && planted < 190; i++) {
    const x = rng.float(-half, half), z = rng.float(-half, 70), h = height(x, z);
    if (h < 2.2 || h > 26 || slope(x, z) > 0.75 || !free(x, z, 1.5) || noise(x * 0.05, z * 0.05 + 7) < 0.42 - h * 0.012) continue;
    const broad = h < 9 && rng.bool(0.55), kind = broad ? mesh.trees[rng.bool(0.6) ? 0 : rng.int(1, 2)] : rng.pick(mesh.pines);
    place(wood, broad ? "tree" : "pine", kind, "tree", { position: [x, h - 0.15, z], yaw: rng.float(0, 6.28), scale: rng.float(0.8, 1.5) * (h > 9 ? 1.35 : 1) });
    taken.push([x, z, 1.4]);
    planted++;
  }
  for (let i = 0, laid = 0; i < 3000 && laid < 70; i++) {
    const x = rng.float(-70, 75), z = rng.float(-75, 64), h = height(x, z);
    if (h < 0.05 || h > 14 || !free(x, z, 0.6)) continue;
    place(meadow, "stone", rng.pick(mesh.rocks), "stone", { position: [x, h - 0.05, z], yaw: rng.float(0, 6), scale: rng.float(0.2, 0.75) });
    laid++;
  }
  for (let i = 0, grown = 0; i < 24000 && grown < 1500; i++) {
    const x = rng.float(-62, 75), z = rng.float(-72, 64), h = height(x, z), near = z > -62 || h < 8;
    if (h < 1.25 || h > 13 || !near || slope(x, z) > 0.55 || !free(x, z, -0.4)) continue;
    const kind = rng.bool(0.62) ? rng.int(0, 1) : rng.int(2, 4), dry = rng.float(0.85, 1.12);
    place(meadow, "grass", mesh.grass[kind], "grass", { position: [x, h - 0.03, z], yaw: rng.float(0, 6.28), scale: rng.float(0.9, 1.45), shadow: false, tint: [dry, 1, dry, 1] });
    grown++;
  }
  // Boats at rest beside the pier. A system lets everything with this component float.
  for (const [i, [x, z, yaw, size]] of ([[px + 3.1, pz + 8.5, 0.15, 0.92], [px - 3.2, pz + 11.5, 3.0, 1], [DOCK[0] + 8, DOCK[2] + 3, 1.75, 0.95]] as const).entries())
    scene.add(`moored${i}`, { model: props.boat, position: [x, 0, z], scale: size }).with(Floating, { height: 0.12, yaw });
});

/** What moves from the first moment on: gulls, and the beams of the lighthouse, which hang on `beams`. */
export function spawnMoving(ctx: StepContext, beams: EntityId): void {
  const rng = new SeededRng("gulls");
  const put = (member: string, node: ContentNode, look: Look, parent?: EntityId) => {
    const id = ctx.spawn({ member });
    ctx.setTransform(id, { position: [0, 0, 0] });
    ctx.add(id, MeshInstance, { mesh: ctx.mesh(node), material: ctx.material(looks[look]), castShadows: look !== "beam", pickable: look !== "beam" });
    if (parent) ctx.setParent(id, parent);
    return id;
  };
  for (let i = 0; i < 6; i++) {
    const gull = put("gull", mesh.gullBody, "solid"), about = { radius: rng.float(12, 34), height: rng.float(11, 19), speed: rng.float(0.16, 0.3) * (i % 2 ? -1 : 1), phase: rng.float(0, 6.28) };
    ctx.add(gull, Gull, about);
    for (const side of [-1, 1]) ctx.add(put("gull.wing", mesh.gullWing, "solid", gull), Gull, { ...about, side });
  }
  for (const i of [0, 1]) put(`beam${i}`, mesh.beam, "beam", beams);
}
