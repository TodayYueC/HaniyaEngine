// The island as a scene, and the light and air of a night and of a morning.
import { defineMaterial, defineScene, Quat, Vec3, type StepContext, type Vec4Tuple } from "@haniya/engine";
import { BELL, HUT, LAMP, SOLID, height } from "./isle";
import { models } from "./models";
import { mix, type Rgb } from "./shapes";

const cut = (name: string, uniforms: { legs?: number; ground?: number } = {}) => defineMaterial(`look.${name}`, { shader: "cut", roughness: 1, uniforms: { legs: 0, ground: 0, ...uniforms }, ...(uniforms.legs ? { displacementBounds: [0, 0.2, 0] as [number, number, number] } : {}) });
export const looks = {
  plain: cut("plain"), rock: cut("rock", { ground: 1 }), legs: cut("legs", { legs: 1 }),
  sea: defineMaterial("look.sea", { shader: "sea", roughness: 1, displacementBounds: [0, 3, 0] }),
  beam: defineMaterial("look.beam", { shader: "beam", baseColor: [1, 0.7, 0.32, 1], alpha: "blend", blend: { color: { src: "one", dst: "one" } }, doubleSided: true, depthWrite: false }),
};
export const REEF = { x: 15, z: -15.5 }, SEA = -0.42;
export const island = defineScene("skerry", (s) => {
  const put = (name: string, mesh: typeof models.isle, x: number, z: number, y = height(x, z), turn = 0, scale: number | [number, number, number] = 1, look = looks.plain) => s.add(name, { mesh, material: look, position: [x, y, z], rotation: Quat.fromEuler(0, turn, 0), scale });
  put("isle", models.isle, 0, 0, 0, 0, 1, looks.rock);
  put("sea", models.sea, 0, 0, SEA, 0, 1, looks.sea);
  put("tower", models.tower, LAMP.x, LAMP.z, height(LAMP.x, LAMP.z) - 0.1); put("hut", models.hut, HUT.x, HUT.z, height(HUT.x, HUT.z) - 0.05, 0.35);
  put("bell post", models.post, BELL.x, BELL.z);
  SOLID.slice(2, 6).forEach((r, i) => { put(`rock ${i}`, i % 2 ? models.rock1 : models.rock0, r.x, r.z, height(r.x, r.z) + r.r * 0.2, i * 2.1, [r.r * 1.12, r.r * (1.1 + 0.2 * i), r.r * 1.05]); });
  for (const [i, [x, z, r]] of ([[REEF.x + 1, REEF.z - 1.6, 1.7], [REEF.x + 4, REEF.z - 0.4, 1.2], [REEF.x + 2.6, REEF.z + 1.4, 0.8], [-17.5, 3, 1], [-18.6, 5, 0.6], [17.4, 6, 1.1], [5, 12.4, 0.7]] as const).entries()) put(`reef ${i}`, i % 2 ? models.rock0 : models.rock1, x, z, SEA, i * 1.3, [r, r * 1.3, r]);
});

export interface Air { sun: Vec3; light: Rgb; strength: number; deep: Rgb; foam: Rgb; ink: Rgb; top: Rgb; edge: Rgb; storm: number; rain: number; exposure: number }
export const airs = {
  dusk: { sun: Vec3.normalize([-0.7, 0.5, 0.35]), light: [0.55, 0.7, 0.78], strength: 0.62, deep: [0.018, 0.075, 0.1], foam: [0.5, 0.62, 0.58], ink: [0.018, 0.05, 0.07], top: [0.02, 0.06, 0.09], edge: [0.12, 0.24, 0.27], storm: 0.7, rain: 0, exposure: 1 },
  night: { sun: Vec3.normalize([-0.6, 0.62, 0.3]), light: [0.42, 0.62, 0.78], strength: 0.42, deep: [0.008, 0.04, 0.06], foam: [0.42, 0.55, 0.53], ink: [0.01, 0.033, 0.052], top: [0.006, 0.02, 0.035], edge: [0.03, 0.085, 0.11], storm: 1.3, rain: 900, exposure: 1 },
  dawn: { sun: Vec3.normalize([0.75, 0.42, 0.42]), light: [1, 0.74, 0.46], strength: 1.05, deep: [0.05, 0.17, 0.2], foam: [0.95, 0.8, 0.62], ink: [0.075, 0.075, 0.1], top: [0.16, 0.34, 0.42], edge: [0.95, 0.6, 0.38], storm: 0.45, rain: 0, exposure: 1 },
} satisfies Record<string, Air>;
export function towards(a: Air, b: Air, t: number): Air {
  const n = (k: "strength" | "storm" | "rain" | "exposure") => a[k] + (b[k] - a[k]) * t, c = (k: "light" | "deep" | "foam" | "ink" | "top" | "edge") => mix(a[k], b[k], t);
  return { sun: Vec3.normalize(Vec3.lerp(a.sun, b.sun, t)), light: c("light"), strength: n("strength"), deep: c("deep"), foam: c("foam"), ink: c("ink"), top: c("top"), edge: c("edge"), storm: n("storm"), rain: n("rain"), exposure: n("exposure") };
}
export function setAir(ctx: StepContext, a: Air, bloom: boolean, lines: number): void {
  const four = (v: Rgb): Vec4Tuple => [...v, 1];
  ctx.setAtmosphere({ hdr: true, toneMap: "neutral", exposure: a.exposure, sky: { mode: "gradient", zenith: [...a.top], horizon: [...a.edge] }, fog: { enabled: true, color: [...a.edge], density: 0.012 }, bloom: { enabled: bloom, threshold: 1, softKnee: 0.5, intensity: 0.12, iterations: 5 }, ibl: { enabled: false } });
  ctx.setUniforms({ ink: four(a.ink), deep: four(a.deep), foam: four(a.foam), storm: a.storm, lines });
}
