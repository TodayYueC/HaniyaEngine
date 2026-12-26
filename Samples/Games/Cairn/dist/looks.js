import { defineMaterial, Quat, Vec3 } from "@haniya/engine";
import { figures } from "./figures";
import { mix, rgb } from "./shapes";
const MOSS = [...rgb("#7f8a3c"), 0.75], SNOW = [0.78, 0.86, 0.95, 1], NONE = [0, 0, 0, 0];
const clay = (name, uniforms, more = {}) => defineMaterial(`look.${name}`, { shader: "clay", roughness: 1, uniforms: { sway: 0, grain: 0.35, cover: NONE, lamp: 3, upright: 0, slabs: 0, veil: 1, ...uniforms }, ...more });
const looks = {
  ground: clay("ground", { grain: 0.3, veil: 0 }),
  plain: clay("plain", {}),
  mossy: clay("mossy", { cover: MOSS, grain: 0.45 }),
  tomb: clay("tomb", { grain: 0.6 }, { baseColor: [0.36, 0.42, 0.52, 1] }),
  snowy: clay("snowy", { cover: SNOW, grain: 0.4 }),
  floor: clay("floor", { grain: 0.3, slabs: 1.4, veil: 0 }, { baseColor: [0.1, 0.105, 0.115, 1] }),
  dark: clay("dark", { grain: 0.8 }, { baseColor: [0.035, 0.038, 0.045, 1] }),
  leaves: clay("leaves", { sway: 0.28, grain: 0.5 }, { doubleSided: true, displacementBounds: [0.5, 0.3, 0.4] }),
  grass: clay("grass", { sway: 0.34, grain: 0.25, upright: 0.85 }, { doubleSided: true, displacementBounds: [0.5, 0.3, 0.4] })
};
const FIGURE = { shader: "clay", roughness: 1, doubleSided: true };
function dress(ctx) {
  for (const f of Object.values(figures)) for (const { material } of ctx.model(f).materials)
    ctx.replaceMaterial(material, { from: material, ...FIGURE, uniforms: { sway: 0, grain: 0.3, cover: NONE, lamp: 2.6, upright: 0, slabs: 0, veil: 0 } });
}
const airs = {
  vale: { sun: Vec3.normalize([-0.62, 0.42, 0.5]), light: rgb("#ffd9a0"), strength: 3.1, far: rgb("#a9b7bd"), thick: 62e-4, glow: rgb("#ffcf94"), mist: rgb("#c9bfae"), mistThick: 6e-3, mistHigh: -4, top: rgb("#3f6e9e"), middle: rgb("#9dbccb"), stars: 0, clouds: 0.5, disc: 12e-4, around: 0.95, exposure: 1 },
  barrow: { sun: Vec3.normalize([0.2, 0.9, 0.3]), light: rgb("#7fa8d8"), strength: 0, far: rgb("#0d1722"), thick: 0.03, glow: rgb("#0d1722"), mist: rgb("#1b3040"), mistThick: 0.02, mistHigh: -0.6, top: rgb("#05080c"), middle: rgb("#0a121a"), stars: 0, clouds: 0, disc: 0, around: 1.6, exposure: 1.15 },
  summit: { sun: Vec3.normalize([0.45, 0.33, -0.7]), light: rgb("#b9b6ff"), strength: 1.5, far: rgb("#55608f"), thick: 0.013, glow: rgb("#8f88c8"), mist: rgb("#8b97c4"), mistThick: 0.03, mistHigh: 0.4, top: rgb("#101838"), middle: rgb("#3b4678"), stars: 1, clouds: 0.34, disc: 0, around: 0.9, exposure: 1.05 },
  dawn: { sun: Vec3.normalize([0.45, 0.2, -0.8]), light: rgb("#ffc27a"), strength: 3.4, far: rgb("#e0a58c"), thick: 6e-3, glow: rgb("#ffb765"), mist: rgb("#d9a894"), mistThick: 5e-3, mistHigh: 0.2, top: rgb("#3d6fae"), middle: rgb("#d9a9a0"), stars: 0, clouds: 0.5, disc: 14e-4, around: 0.95, exposure: 1 }
};
function blend(a, b, t) {
  const n = (k) => a[k] + (b[k] - a[k]) * t, c = (k) => mix(a[k], b[k], t);
  return {
    sun: Vec3.normalize(Vec3.lerp(a.sun, b.sun, t)),
    light: c("light"),
    far: c("far"),
    glow: c("glow"),
    mist: c("mist"),
    top: c("top"),
    middle: c("middle"),
    strength: n("strength"),
    thick: n("thick"),
    mistThick: n("mistThick"),
    mistHigh: n("mistHigh"),
    stars: n("stars"),
    clouds: n("clouds"),
    disc: n("disc"),
    around: n("around"),
    exposure: n("exposure")
  };
}
function setAir(ctx, a, bloom = true) {
  ctx.setAtmosphere({
    hdr: true,
    toneMap: "neutral",
    exposure: a.exposure,
    sky: { mode: "none", shader: "heavens" },
    fog: { enabled: true, shader: "air" },
    bloom: { enabled: bloom, threshold: 1.1, softKnee: 0.5, intensity: 0.08, iterations: 6 },
    ibl: { enabled: true, intensity: a.around, envSize: 128, irradianceSize: 16, prefilterSize: 64 }
  });
  ctx.setUniforms({ airColor: [...a.far, a.thick], airSun: [...a.glow, a.mistHigh], airLow: [...a.mist, a.mistThick], skyTop: [...a.top, a.stars], skyMiddle: [...a.middle, a.clouds], skyLight: [...a.light, a.disc] });
}
const sunTurn = (a) => Quat.look(Vec3.negate(a.sun));
export {
  MOSS,
  NONE,
  SNOW,
  airs,
  blend,
  dress,
  looks,
  setAir,
  sunTurn
};
