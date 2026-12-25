// Emits TypeScript declarations for M2-C Atmosphere and declarative RenderPipeline APIs.
#include "Internal.hpp"
#include <haniya/render/Names.hpp>
#include <ostream>

namespace haniya::script {

void emitPipelineDts(std::ostream& out) {
    out << "  export type ToneMapName = " << render::nameUnion<render::ToneMap>() << ";\n";
    out << "  export type SkyModeName = " << render::nameUnion<render::SkyMode>() << ";\n";
    out << "  export interface BloomDesc { enabled?: boolean; threshold?: number; softKnee?: number; intensity?: number; iterations?: number; }\n";
    out << "  export type PassTextureInput = string | TextureHandle | { target?: string; texture?: TextureHandle; filter?: FilterMode; wrap?: WrapInput; };\n";
    out << "  export type PassStorageTextureInput = string | TextureHandle | { target?: string; texture?: TextureHandle; mip?: number; layer?: number; access?: StorageAccessName; };\n";
    out << "  export type PassBufferInput = BufferHandle | { buffer: BufferHandle; access?: BufferAccessName; };\n";
    out << "  /** What a shader declares, by name. */\n"
           "  export interface ShaderInputs { uniforms?: Record<string, UniformValueInput>; textures?: Record<string, PassTextureInput>; buffers?: Record<string, PassBufferInput>; }\n";
    out << "  /** shader: one compiled with the \"fog\" hook, instead of the built-in formula. Give what it declares beside it; its textures may be targets that earlier passes drew. */\n"
           "  export interface FogDesc extends ShaderInputs { enabled?: boolean; shader?: string; density?: number; start?: number; end?: number; height?: number; heightFalloff?: number; color?: [number, number, number]; sunScatter?: number; sunColor?: [number, number, number]; }\n";
    out << "  /** shader: one compiled with the \"sky\" hook, instead of mode; it also lights the scene through ibl, which follows its uniforms and textures.\n"
           "      Not what a shader draws into a texture: raise ibl.version for that. Its textures are handles, not targets. */\n"
           "  export interface SkyDesc extends ShaderInputs { /** What defineSky made, with the light it gives. */ baked?: BakedSky | string; /** A cube instead of mode, such as one a compute shader wrote. */ texture?: TextureHandle | null; mode?: SkyModeName; shader?: string; zenith?: [number, number, number]; horizon?: [number, number, number]; ground?: [number, number, number]; sunDirection?: [number, number, number] | null; sunColor?: [number, number, number] | null; sunIntensity?: number; exposure?: number; }\n";
    out << "  export interface IblDesc { enabled?: boolean; intensity?: number; envSize?: number; irradianceSize?: number; prefilterSize?: number; version?: number;\n"
           "    /** Cubes to use instead of computing them from the sky; sky.baked brings both. */ irradiance?: TextureHandle | null; reflections?: TextureHandle | null; }\n";
    out << "  /** n x 1 texels, or n * n x n for all colours together: red along each square, green downwards, blue from square to square. encoded: indexed by and holding colours as they are shown, as tables of\n"
           "      image editors do; otherwise linear. baked: one that bake.grade made. */\n"
           "  export interface LutDesc { texture?: TextureHandle | null; baked?: TextureHandle | null; encoded?: boolean; intensity?: number; }\n";
    out << "  export interface AtmosphereDesc { hdr?: boolean; toneMap?: ToneMapName; exposure?: number; bloom?: BloomDesc; fog?: FogDesc; sky?: SkyDesc; ibl?: IblDesc; lut?: LutDesc; }\n";
    out << "  export type PassSlotName = " << render::nameUnion<render::PassSlot>() << ";\n";
    out << "  export type PassKindName = " << render::nameUnion<render::PassKind>() << ";\n";
    out << "  export type BufferAccessName = " << render::nameUnion<render::BufferAccess>() << ";\n";
    out << "  export type StorageAccessName = " << render::nameUnion<render::StorageAccess>() << ";\n";
    out << "  export interface RenderTargetDesc { name: string; width?: number; height?: number; scale?: number; format?: PixelFormat; usage?: readonly TextureUsageFlag[]; }\n";
    out << "  export type PassOutputInput = string | TextureHandle | { target?: string; texture?: TextureHandle; mip?: number; layer?: number; /** Whole numbers for a target of integers. Without it the pass draws over what is there. */ clearColor?: [number, number, number, number]; blend?: BlendInput; channels?: string; };\n";
    out << "  export interface PassDrawDesc { vertices?: number; instances?: number; firstVertex?: number; firstInstance?: number; indirectBuffer?: BufferHandle; indirectOffset?: number; indirectCount?: number; indirectStride?: number; }\n";
    out << "  export interface PassCameraDesc { transform?: TransformData; lens?: LensData; }\n";
    out << "  export type SceneQueueName = " << render::nameUnion<render::SceneQueue>() << ";\n";
    out << "  export interface RenderPassDesc extends ShaderInputs {\n";
    out << "    name: string; kind?: PassKindName;\n"
           "    /** Before afterOpaque, what a pass draws into the scene lies on the sky and under the objects. */\n"
           "    slot?: PassSlotName; shader?: string;\n";
    out << "    /** Instead of a shader: what a C++ extension records with Vulkan itself, by the name in its haniya_extension_vulkan. It finds what the pass names here: textures,\n"
           "        storageTextures, buffers, uniforms, and for kind \"graphics\" outputs (attachments in the order of their names) and depthTarget. */\n"
           "    native?: string;\n";
    out << "    after?: readonly string[]; before?: readonly string[];\n";
    out << "    dispatch?: readonly [number, number, number];\n";
    out << "    /** Where the colour goes: a target or one level and layer of a texture. The scene when neither is given. */\n";
    out << "    outputTarget?: string; outputTexture?: TextureHandle | null; outputMip?: number; outputLayer?: number;\n";
    out << "    /** For a shader that declares outputs, by their names, instead of outputTarget and outputTexture. All have the same size. */\n";
    out << "    outputs?: Record<string, PassOutputInput>;\n";
    out << "    /** A \"d32f\" target or \"sceneDepth\" to test and write depth in. clearDepth: by default only with renderScene.\n"
           "        With render.antialias.samples \"sceneDepth\" has the depth of the first sample; on thin edges it is not that of a pass that draws without multisample. */\n";
    out << "    depthTarget?: string; clearDepth?: boolean;\n";
    out << "    clearColor?: [number, number, number, number] | null;\n";
    out << "    /** Draws the scene as it looks; with a shader that has the \"output\" hook, what that keeps of every surface, such as normals for later passes.\n"
           "        queue: which part of it, by default all, or with a shader the opaque part. */\n";
    out << "    queue?: SceneQueueName;\n";
    out << "    renderScene?: boolean; viewIndex?: number | null; camera?: PassCameraDesc; renderSky?: boolean;\n";
    out << "    draw?: PassDrawDesc; cull?: CullMode; blend?: BlendInput; channels?: string; depthCompare?: CompareName; stencil?: StencilDesc;\n";
    out << "    depthTest?: boolean; depthWrite?: boolean; attachSceneDepth?: boolean;\n";
    out << "    /** Draws into the samples of the scene (render.antialias.samples), so that edges are as smooth as those of the scene. For passes that draw shapes; one that covers\n"
           "        the picture gains nothing. It cannot read the picture it draws into; \"sceneDepth\" it may read as long as it does not write depth. */\n";
    out << "    multisample?: boolean;\n";
    out << "    storageTextures?: Record<string, PassStorageTextureInput>;\n";
    out << "  }\n";
    out << "  export interface RenderTextureDesc {\n";
    out << "    width: number; height: number;\n";
    out << "    /** rgba8 by default. The float formats keep values outside of 0..1. */\n";
    out << "    format?: Exclude<PixelFormat, \"d32f\">;\n";
    out << "    /** True by default for rgba8: the shader's linear colours are stored as sRGB. False for masks, normals and other data. */\n";
    out << "    srgb?: boolean; filter?: FilterMode; wrap?: WrapInput; name?: string;\n";
    out << "    /** A shader compiled with mode \"pass\". It runs once per pixel. */\n";
    out << "    shader: string;\n";
    out << "    uniforms?: Record<string, UniformValueInput>; textures?: Record<string, TextureHandle | { texture: TextureHandle; filter?: FilterMode; wrap?: WrapInput }>; buffers?: Record<string, BufferHandle>;\n";
    out << "    /** Draws over this texture instead of creating one. It may be one of the inputs. */\n";
    out << "    into?: TextureHandle;\n";
    out << "  }\n";
    out << "  export interface RenderPipelineDesc { targets?: readonly RenderTargetDesc[]; passes?: readonly RenderPassDesc[];\n"
           "    /** What the engine itself draws of the scene, all by default. \"transparent\" leaves the opaque part to your passes: they fill \"sceneDepth\" before, and light it in the afterOpaque slot. */\n"
           "    scene?: SceneQueueName; }\n";
}

}  // namespace haniya::script
