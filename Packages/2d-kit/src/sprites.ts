/** Atlases, clips and looks, and the materials that sprites and maps are drawn with. */
import {
  defineAsset, defineSystem, ext, gen, MeshInstance,
  type BufferHandle, type ContentNode, type EntityId, type GeneratorContext, type MaterialDesc, type MaterialHandle, type MeshHandle, type StepContext, type TextureHandle, type UniformValueInput,
} from "@haniya/engine";
import { Sprite, SpriteAnimation } from "./components";
import { clipOf, specOf, type AtlasOptions, type ClipOptions } from "./data";
import { lightTextures } from "./lights";
import { spriteShader, type LookCode } from "./shaders";

export interface LookOptions extends Pick<MaterialDesc, "blend" | "alpha" | "cutoff" | "depthWrite" | "depthTest" | "depthCompare" | "stencil" | "polygonOffset" | "channels"> {
  /** Slang: void look(inout Surface s, SpriteInfo i, SurfaceContext ctx). s.albedo is the picture times Sprite.color; light comes after it. README.md says what SpriteInfo has. */
  code?: string;
  uniforms?: LookCode["uniforms"];
  /** Their values when the game starts; sprites.setLook changes them. */
  values?: Record<string, UniformValueInput>;
  textures?: Readonly<Record<string, ContentNode>>;
  /** "2d" by Light2D, "scene" by the lights of a 3D scene, "none" always as bright as the picture. */
  lighting?: LookCode["lighting"];
}
interface Atlas { key: string; o: Pick<AtlasOptions, "alpha" | "filter" | "around">; pages: ContentNode; normals?: ContentNode; version: number; changes: number; reach: number; frames?: BufferHandle; size: number; materials: Map<string, MaterialHandle> }
interface Look { shader: string; o: LookOptions; edits: number }

const atlases: Atlas[] = [], looks = new Map<string, Look>();
let flat: TextureHandle | undefined, quad: MeshHandle | undefined;
ext.kit2d_forgetMaterials();

/** What tiles.set shares with sprites.atlas. What the pictures are may only be known to a generator, from the files it reads. */
export function addAtlas(key: string, o: Omit<AtlasOptions, "pictures">, pictures: (g: GeneratorContext) => AtlasOptions["pictures"], files: string[], bumps: boolean, tile: boolean): void {
  if (atlases.some((a) => a.key === key)) throw new RangeError(`there is an atlas or tile set "${key}" already`);
  const make = (part: string, op: (...inputs: never[]) => ContentNode) => defineAsset(`${key}.${part}`, (g) => {
    const { inputs, normals, spec } = specOf(g, { ...o, pictures: pictures(g) }, tile);
    return op(...([...inputs, ...normals, { spec: JSON.stringify(spec) }] as never[]));
  }, { files });
  const pages = make("pages", gen.sprite_pages as never);
  make("frames", gen.sprite_frames as never);  // The library reads it by its key.
  atlases.push({ key, o, pages, ...(bumps && { normals: make("normals", gen.sprite_normals as never) }), version: -1, changes: 0, reach: 0, size: 0, materials: new Map() });
  ext.kit2d_atlas(key);
}

function look(name: string): Look {
  const known = looks.get(name);
  if (known) return known;
  if (name) throw new RangeError(`Sprite.look: there is no look "${name}"; sprites.look made ${[...looks.keys()].filter(Boolean).join(", ") || "none"}`);
  return defineLook("", {});
}
function defineLook(name: string, o: LookOptions): Look {
  const made: Look = { shader: spriteShader(name ? `kit2d.look.${name}` : "kit2d.sprite", { ...(o.code !== undefined && { code: o.code }), ...(o.uniforms && { uniforms: o.uniforms }), textures: Object.keys(o.textures ?? {}), lighting: o.lighting ?? "2d" }), o, edits: 0 };
  looks.set(name, made);
  return made;
}
defineLook("", {});

const bufferOf = (ctx: StepContext, at: number): BufferHandle => ctx.createBuffer({ name: `${atlases[at]!.key} frames`, data: ext.kit2d_frames(at), usage: ["storage", "transferDst"] });
const descOf = (ctx: StepContext, a: Atlas, name: string): MaterialDesc => {
  const { shader, o } = look(name), light = lightTextures(ctx), numbers = ext.kit2d_atlases(), at = 1 + atlases.indexOf(a) * 6, alpha = o.alpha ?? a.o.alpha ?? "blend";
  flat ??= ctx.createTexture({ name: "kit2d flat", width: 1, height: 1, layers: 1, dimension: "2dArray", pixels: Uint8Array.of(128, 128, 255, 255), srgb: false, mipmaps: false });
  const around = a.o.around ?? (a.o.filter === "smooth" ? 4 : 2), filter = { filter: "linear", wrap: "clamp" } as const;
  return {
    name: `${a.key} ${name}`, shader, unlit: o.lighting !== "scene", doubleSided: true, alpha, cutoff: o.cutoff ?? 0.5, roughness: 1,
    ...(o.blend && { blend: o.blend }), ...(o.depthWrite !== undefined && { depthWrite: o.depthWrite }), ...(o.depthTest !== undefined && { depthTest: o.depthTest }), ...(o.depthCompare && { depthCompare: o.depthCompare }),
    ...(o.stencil && { stencil: o.stencil }), ...(o.polygonOffset && { polygonOffset: o.polygonOffset }), ...(o.channels !== undefined && { channels: o.channels }),
    displacementBounds: [a.reach, a.reach, 0],
    uniforms: { page: [numbers[at + 2]!, numbers[at + 3]!], pixels: a.o.filter !== "smooth", bumpy: a.normals !== undefined, levels: Math.log2((around + 1) / 1.5), around, ...o.values },
    textures: {
      pages: { texture: ctx.texture(a.pages), ...filter }, bumps: { texture: a.normals ? ctx.texture(a.normals) : flat, ...filter },
      ...((o.lighting ?? "2d") === "2d" && { light: { texture: light[0], ...filter }, lightFrom: { texture: light[1], ...filter } }),
      ...Object.fromEntries(Object.entries(o.textures ?? {}).map(([k, t]) => [k, ctx.texture(t)])),
    },
    buffers: { frames: a.frames! },
  };
};

/** The material of an atlas with a look, by its number in the library. */
export function materialOf(ctx: StepContext, at: number, name: string): MaterialHandle {
  const a = atlases[at]!, known = a.materials.get(name);
  if (known) return known;
  const made = ctx.createMaterial(descOf(ctx, a, name));
  a.materials.set(name, made);
  ext.kit2d_material(at, name, made);
  return made;
}

// Buffers and materials follow the pictures: when they were loaded, made anew, or tiles of them move on.
function renew(ctx: StepContext): void {
  const numbers = ext.kit2d_atlases(), reach = numbers[0]!;
  for (const [i, a] of atlases.entries()) {
    const [version, count, , , , changes] = numbers.subarray(1 + i * 6) as unknown as [number, number, number, number, number, number];
    if (!version) continue;
    const fresh = version !== a.version;
    if (fresh || changes !== a.changes) {
      if (a.frames && count === a.size) ctx.updateBuffer(a.frames, 0, ext.kit2d_frames(i));
      else {
        if (a.frames) ctx.releaseBuffer(a.frames);
        a.frames = bufferOf(ctx, i), a.size = count;
      }
    }
    const larger = reach > a.reach;
    a.version = version, a.changes = changes;
    if (larger) a.reach = reach * 1.5;  // Not again for each that is a little larger.
    if (fresh || larger) for (const [name, m] of a.materials) ctx.replaceMaterial(m, descOf(ctx, a, name));
  }
}

defineSystem({
  name: "kit2d.dress", phase: "PostGame", reads: [], writes: [Sprite, SpriteAnimation, MeshInstance],
  run(ctx) {
    if (!quad) {
      quad = ctx.createMesh({ positions: Float32Array.of(0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0), normals: Float32Array.of(0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1), uvs: Float32Array.of(0, 0, 1, 0, 1, 1, 0, 1), uvs1: new Float32Array(8), indices: Uint32Array.of(0, 1, 2, 0, 2, 3) });
      ext.kit2d_quad(quad);
      ctx.setUniforms({ kit2d_on: 0, kit2d_area: [0, 0, 1, 1], kit2d_ambient: [0, 0, 0] });
    }
    renew(ctx);
    const next = ext.kit2d_followed();
    if (next) for (const [id, clip] of JSON.parse(next) as [string, string][]) ctx.set(BigInt(id) as EntityId, SpriteAnimation, { clip, time: 0, then: "" });
    const bare = ext.kit2d_bare();
    if (!bare.length) return;
    const who = ext.kit2d_bareWho(), names = ext.kit2d_bareLooks().split("\n");
    for (let i = 0; i < who.length; ++i) {
      const n = bare.subarray(i * 10, i * 10 + 10), e = who[i] as EntityId;
      const what = { mesh: quad, material: materialOf(ctx, n[0]!, names[i]!), layers: n[1]!, params: [n[2]!, n[3]!, n[4]!, n[5]!] as [number, number, number, number], tint: [n[6]!, n[7]!, n[8]!, n[9]!] as [number, number, number, number], castShadows: false };
      if (ctx.has(e, MeshInstance)) ctx.set(e, MeshInstance, what);
      else ctx.add(e, MeshInstance, what);
    }
  },
});

export interface PictureInfo { width: number; height: number; /** From its lower left corner. */ pivot: [number, number]; /** Units of the world in a pixel. */ unit: number; atlas: string; }
export const sprites = {
  /** Packs pictures together and gives them names for Sprite.image. At the top level of a file. */
  atlas(key: string, o: AtlasOptions): void {
    const all = Object.values(o.pictures);
    addAtlas(key, o, () => o.pictures, all.flatMap((p) => ("aseprite" in p ? [p.aseprite] : [])), all.some((p) => "normals" in p && p.normals !== undefined), false);
  },
  /** A clip from any pictures, for SpriteAnimation.clip. At the top level of a file, or when a game makes one up. */
  clip(name: string, o: ClipOptions): void { ext.kit2d_clip(name, JSON.stringify(clipOf(name, o))); },
  /** A way to draw, for Sprite.look: outlines, flashes, dissolving, glowing, other blending. At the top level of a file. */
  look(name: string, o: LookOptions): void {
    if (!name) throw new RangeError("sprites.look needs a name");
    if (looks.has(name)) throw new RangeError(`there is a look "${name}" already`);
    defineLook(name, o);
  },
  /** Changes values of a look for all that have it. */
  setLook(ctx: StepContext, name: string, values: Record<string, UniformValueInput>): void {
    const l = look(name);
    l.o = { ...l.o, values: { ...l.o.values, ...values } };
    for (const a of atlases) {
      const m = a.materials.get(name);
      if (m) ctx.replaceMaterial(m, descOf(ctx, a, name));
    }
  },
  /** How large a picture is in the world. */
  picture(name: string): PictureInfo | null {
    const n = ext.kit2d_picture(name);
    return n.length ? { atlas: atlases[n[0]!]!.key, width: n[2]!, height: n[3]!, pivot: [n[4]!, n[5]!], unit: n[6]! } : null;
  },
  /** What a sprite shows now: the picture, and where its clip is. */
  now(e: EntityId): { image: string; clip?: string; number?: number; time?: number } | null {
    const text = ext.kit2d_sprite(e);
    return text ? (JSON.parse(text) as { image: string }) : null;
  },
  /** Starts a clip, unless it plays already; `again` starts it anew. `then` comes after one that does not loop. A system that calls it writes SpriteAnimation. */
  play(ctx: StepContext, e: EntityId, clip: string, o: { again?: boolean; speed?: number; then?: string } = {}): void {
    const now = ctx.get(e, SpriteAnimation);
    const want = { clip, playing: true, then: o.then ?? "", ...(o.speed !== undefined && { speed: o.speed }) };
    if (!now) ctx.add(e, SpriteAnimation, want);
    else if (now.clip !== clip || o.again || !now.playing) ctx.set(e, SpriteAnimation, { ...want, time: 0 });
  },
  /** The names of all pictures, by their atlas. */
  names: (): Record<string, string[]> => Object.fromEntries((JSON.parse(ext.kit2d_names()) as { key: string; names: string[] }[]).map((a) => [a.key, a.names])),
  clips: (): Record<string, { images: string[]; ends: number[]; loop: boolean }> => JSON.parse(ext.kit2d_clips()) as never,
};
