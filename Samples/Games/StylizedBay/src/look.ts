import { MeshInstance, type BufferHandle, type EntityId, type MaterialHandle, type StepContext, type TextureHandle } from "@haniya/engine";
import { linear, paint } from "./color";
import { depths, picturesOf, props } from "./assets";
import { GROUND_AREA } from "./terrain";
import { Dress, each } from "./world";

export type Look = "solid" | "ground" | "stone" | "grass" | "tree" | "cloth" | "timber" | "glass" | "lamp" | "beam" | "water" | "fish" | "tea" | "pier" | "banner";
export const WAKE = 40, MOTES = 100_000, SPRAY = 9_000;

let made: { materials: Record<Look, MaterialHandle>; ground: TextureHandle; wake: BufferHandle; motes: BufferHandle } | undefined;

/** Everything drawn uses one of these. They are made on first use, so again after a reload of the scripts. */
function make(ctx: StepContext): NonNullable<typeof made> {
  const ground = ctx.createTexture({ name: "ground heights", width: depths.width, height: depths.height, format: "r16f", pixels: depths.pixels, wrap: "clamp" });
  const wake = ctx.createBuffer({ name: "wake", size: WAKE * 16, usage: ["storage"] }), motes = ctx.createBuffer({ name: "motes", size: MOTES * 32, usage: ["storage"] });
  const toon = (name: Look, grain: number, more = {}, sway = 0, glow = 0, upright = 0) => ctx.createMaterial({ name, roughness: 1, shader: "toon", uniforms: { grain, sway, glow, upright }, ...more });
  const sign = (name: Look, node: (typeof picturesOf)[keyof typeof picturesOf], sway = 0) => toon(name, 0.05, { baseTexture: ctx.texture(node), doubleSided: true, displacementBounds: [sway, sway, sway] }, sway, 0.12);
  return {
    ground, wake, motes,
    materials: {
      solid: toon("solid", 0.16), ground: toon("ground", 0.14), stone: toon("stone", 0.3), timber: toon("timber", 0.2, { baseColor: [...linear(paint.dark), 1] }),
      grass: toon("grass", 0.12, { doubleSided: true, displacementBounds: [0.4, 0.2, 0.3] }, 0.3, 0, 1),
      tree: toon("tree", 0.3, { displacementBounds: [0.4, 0.2, 0.3] }, 0.22),
      cloth: toon("cloth", 0.05, { doubleSided: true, displacementBounds: [0.4, 0.2, 0.3] }, 0.28, 0.1),
      glass: toon("glass", 0, {}, 0, 0.6), lamp: toon("lamp", 0, {}, 0, 1.5),
      beam: ctx.createMaterial({ name: "beam", shader: "beam", uniforms: { strength: 0 }, blend: "additive", alpha: "blend", depthWrite: false, doubleSided: true, unlit: true }),
      water: ctx.createMaterial({
        name: "water", shader: "water", alpha: "blend", depthWrite: true, roughness: 0.12, displacementBounds: [0, 0.5, 0],
        uniforms: { area: GROUND_AREA, wakeCount: { type: "uint", value: 0 } }, textures: { ground: { texture: ground, wrap: "clamp" } }, buffers: { wake },
      }),
      fish: sign("fish", picturesOf.fish), tea: sign("tea", picturesOf.tea), pier: sign("pier", picturesOf.pier), banner: sign("banner", picturesOf.festival, 0.12),
    },
  };
}

export const looks = (ctx: StepContext) => resources(ctx).materials;
export function resources(ctx: StepContext): NonNullable<typeof made> {
  if (made) return made;
  made = make(ctx);
  // Imported models keep their colours and take on the shader of everything else.
  const seen = new Set<string>();
  for (const model of Object.values(props)) for (const { material, name } of ctx.model(model).materials) {
    if (seen.has(`${material}`)) continue;
    seen.add(`${material}`);
    ctx.replaceMaterial(material, { from: material, shader: "toon", doubleSided: true, uniforms: { grain: 0.12, sway: 0, upright: 0, glow: /Glow/.test(name) ? 2.2 : 0 } });
  }
  const { materials } = made;
  each(ctx, Dress, id => ctx.set(id as EntityId, MeshInstance, { material: materials[ctx.get(id, Dress)!.look as Look] }));
  return made;
}

/** How much windows and lamps shine from inside, by the light of the day. */
export function setGlow(ctx: StepContext, day: number, lamp: number): void {
  const { materials } = resources(ctx), night = 1 - day;
  const glow = (look: Look, value: number, more = {}) => ctx.replaceMaterial(materials[look], { from: materials[look], uniforms: { glow: value }, ...more });
  glow("glass", 0.35 + 2.4 * night * night);
  glow("lamp", 0.5 + 1.2 * night + lamp * 9);
  ctx.replaceMaterial(materials.beam, { from: materials.beam, uniforms: { strength: lamp } });
}
export const setWake = (ctx: StepContext, points: Float32Array, count: number) => {
  const { wake, materials } = resources(ctx);
  ctx.updateBuffer(wake, 0, points);
  if (count <= WAKE) ctx.replaceMaterial(materials.water, { from: materials.water, uniforms: { wakeCount: { type: "uint", value: count } } });
};
