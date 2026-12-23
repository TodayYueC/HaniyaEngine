import { defineMaterial, type BufferHandle, type ContentNode, type StaticMaterialDesc, type StepContext } from "@haniya/engine";
import { linear, paint } from "./color";
import { depths, picturesOf, props } from "./assets";
import { GROUND_AREA } from "./terrain";

export type Look = "solid" | "ground" | "stone" | "grass" | "tree" | "cloth" | "timber" | "glass" | "lamp" | "beam" | "water" | "fish" | "tea" | "pier" | "banner";
export const WAKE = 40, MOTES = 100_000, SPRAY = 9_000;

const material = (name: Look, desc: StaticMaterialDesc) => defineMaterial(`look.${name}`, desc);
const toon = (name: Look, grain: number, more: StaticMaterialDesc = {}, sway = 0, glow = 0, upright = 0) => material(name, { roughness: 1, shader: "toon", uniforms: { grain, sway, glow, upright }, ...more });
const sign = (name: Look, image: ContentNode, sway = 0) => toon(name, 0.05, { baseTexture: image, doubleSided: true, displacementBounds: [sway, sway, sway] }, sway, 0.12);
/** Everything drawn wears one of these. */
export const looks: Record<Look, ContentNode> = {
  solid: toon("solid", 0.16), ground: toon("ground", 0.14), stone: toon("stone", 0.3), timber: toon("timber", 0.2, { baseColor: [...linear(paint.dark), 1] }),
  grass: toon("grass", 0.12, { doubleSided: true, displacementBounds: [0.4, 0.2, 0.3] }, 0.3, 0, 1),
  tree: toon("tree", 0.3, { displacementBounds: [0.4, 0.2, 0.3] }, 0.22),
  cloth: toon("cloth", 0.05, { doubleSided: true, displacementBounds: [0.4, 0.2, 0.3] }, 0.28, 0.1),
  glass: toon("glass", 0, {}, 0, 0.6), lamp: toon("lamp", 0, {}, 0, 1.5),
  beam: material("beam", { shader: "beam", uniforms: { strength: 0 }, blend: "additive", alpha: "blend", depthWrite: false, doubleSided: true, unlit: true }),
  // The wake is written by the game, so it is given in resources().
  water: material("water", {
    shader: "water", alpha: "blend", depthWrite: true, roughness: 0.12, displacementBounds: [0, 0.5, 0],
    uniforms: { area: GROUND_AREA, wakeCount: { type: "uint", value: 0 } }, textures: { ground: { texture: depths, wrap: "clamp" } },
  }),
  fish: sign("fish", picturesOf.fish), tea: sign("tea", picturesOf.tea), pier: sign("pier", picturesOf.pier), banner: sign("banner", picturesOf.festival, 0.12),
};

let made: { wake: BufferHandle; motes: BufferHandle } | undefined;
/** What only a running game has. Made on first use, so again after a reload of the scripts. */
export function resources(ctx: StepContext): NonNullable<typeof made> {
  if (made) return made;
  made = { wake: ctx.createBuffer({ name: "wake", size: WAKE * 16, usage: ["storage"] }), motes: ctx.createBuffer({ name: "motes", size: MOTES * 32, usage: ["storage"] }) };
  const water = ctx.material(looks.water);
  ctx.replaceMaterial(water, { from: water, buffers: { wake: made.wake } });
  // Imported models keep their colours and take on the shader of everything else.
  const seen = new Set<string>();
  for (const model of Object.values(props)) for (const { material, name } of ctx.model(model).materials) {
    if (seen.has(`${material}`)) continue;
    seen.add(`${material}`);
    ctx.replaceMaterial(material, { from: material, shader: "toon", doubleSided: true, uniforms: { grain: 0.12, sway: 0, upright: 0, glow: /Glow/.test(name) ? 2.2 : 0 } });
  }
  return made;
}

/** How much windows and lamps shine from inside, by the light of the day. */
export function setGlow(ctx: StepContext, day: number, lamp: number): void {
  const night = 1 - day, set = (look: Look, uniforms: Record<string, number>) => ctx.replaceMaterial(ctx.material(looks[look]), { from: ctx.material(looks[look]), uniforms });
  set("glass", { glow: 0.35 + 2.4 * night * night });
  set("lamp", { glow: 0.5 + 1.2 * night + lamp * 9 });
  set("beam", { strength: lamp });
}
export const setWake = (ctx: StepContext, points: Float32Array, count: number) => {
  const { wake } = resources(ctx), water = ctx.material(looks.water);
  ctx.updateBuffer(wake, 0, points);
  if (count <= WAKE) ctx.replaceMaterial(water, { from: water, uniforms: { wakeCount: { type: "uint", value: count } } });
};
