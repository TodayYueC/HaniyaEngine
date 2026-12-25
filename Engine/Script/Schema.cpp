#include "Internal.hpp"
#include <haniya/render/Names.hpp>
#include <nlohmann/json.hpp>
#include <cctype>
#include <sstream>

namespace haniya::script {
namespace {

std::string tsColumnType(FieldKind kind) {
    switch (kind) {
    case FieldKind::F32:
    case FieldKind::Vec2:
    case FieldKind::Vec3:
    case FieldKind::Vec4: return "Float32Array";
    case FieldKind::F64: return "Float64Array";
    case FieldKind::I32: return "Int32Array";
    case FieldKind::Bool: return "Uint8Array";
    case FieldKind::Entity: return "BigUint64Array";
    case FieldKind::String: return "string[]";
    }
    return "unknown";
}

std::string tsValueType(FieldKind kind) {
    switch (kind) {
    case FieldKind::F32:
    case FieldKind::F64:
    case FieldKind::I32: return "number";
    case FieldKind::Bool: return "boolean";
    case FieldKind::Vec2: return "[number, number]";
    case FieldKind::Vec3: return "[number, number, number]";
    case FieldKind::Vec4: return "[number, number, number, number]";
    case FieldKind::Entity: return "EntityId";
    case FieldKind::String: return "string";
    }
    return "unknown";
}

bool isJsIdent(std::string_view s) {
    if (s.empty()) return false;
    const unsigned char c0 = static_cast<unsigned char>(s[0]);
    if (!(std::isalpha(c0) || c0 == '_' || c0 == '$')) return false;
    for (std::size_t i = 1; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (!(std::isalnum(c) || c == '_' || c == '$')) return false;
    }
    return true;
}

bool isParameter(std::string_view s) {
    static const std::set<std::string_view> reserved{"arguments", "await", "break", "case", "catch", "class", "const", "continue", "debugger", "default", "delete", "do",
        "else", "enum", "eval", "export", "extends", "false", "finally", "for", "function", "if", "implements", "import", "in", "instanceof", "interface", "let", "new",
        "null", "opts", "package", "params", "private", "protected", "public", "return", "static", "super", "switch", "this", "throw", "true", "try", "typeof", "var",
        "void", "while", "with", "yield"};
    return isJsIdent(s) && !reserved.contains(s);
}

void emitOperatorsDts(std::ostringstream& out, const content::Registry& registry) {
    out << "  export interface NodeOptions extends AssetOptions { key?: string; }\n";
    out << "  export const gen: {\n";
    for (const auto& [name, op] : registry.operators()) {
        if (op.category == "asset" || op.category == "scene") continue;  // asset.* has its own declarations; scenes and materials are functions.
        // What it takes, where the parameters of the function cannot say it.
        std::string takes;
        for (std::size_t i = 0; i < op.inputNames.size(); ++i)
            takes += (i ? ", " : "Takes ") + op.inputNames[i] + " (" + (op.inputKinds[i] == "any" ? "all kinds" : op.inputKinds[i]) + (i >= op.inputs ? ", optional)" : ")");
        if (!takes.empty()) takes += op.more ? " and more of the last." : ".";
        if (!op.summary.empty() || !takes.empty()) out << "    /** " << op.summary << (op.summary.empty() || takes.empty() ? "" : " ") << takes << " */\n";
        std::ostringstream params;
        params << "NodeOptions";
        const bool hasFields = !op.defaults.empty() || !op.stringDefaults.empty() ||
                               !op.arrayDefaults.empty() || op.contours || op.optionalContours;
        if (hasFields) {
            params << " & { ";
            params << operatorParamsDts(op);
            params << "}";
        }
        out << "    " << tsPropName(name) << "(";
        if (op.more || (op.maxInputs && *op.maxInputs > op.inputs)) {
            out << "...args: (ContentNode | (" << params.str() << "))[]";
        } else {
            for (std::size_t i = 0; i < op.inputs; ++i) {
                if (i) out << ", ";
                out << (i < op.inputNames.size() && isParameter(op.inputNames[i]) ? op.inputNames[i] : "in" + std::to_string(i)) << ": ContentNode";
            }
            if (op.inputs) out << ", ";
            out << "params?: " << params.str() << ", opts?: NodeOptions";
        }
        out << "): ContentNode;\n";
    }
    out << "  };\n";
}

std::string buildModuleDts(const content::Registry& registry,
                           const Services& services,
                           const Instance* active) {
    std::ostringstream out;
    out << "// Generated from single-source Engine/Script/Schema.cpp. Do not hand-edit.\n";
    out << "/** Lines for whoever develops the game: haniya v2, test and preview give them as \"log\", servers print them. Objects are shown as JSON. */\n"
           "interface Console { log(...values: unknown[]): void; info(...values: unknown[]): void; debug(...values: unknown[]): void; warn(...values: unknown[]): void; error(...values: unknown[]): void; }\n"
           "declare var console: Console;\n";
    out << "declare module \"@haniya/engine\" {\n";
    out << "  const EntityBrand: unique symbol;\n";
    out << "  const ResourceBrand: unique symbol;\n";
    out << "  export type EntityId = bigint & { readonly [EntityBrand]: \"EntityId\" };\n";
    out << "  export type Seed64 = bigint;\n";
    out << "  export type MeshHandle = bigint & { readonly [ResourceBrand]: \"Mesh\" };\n";
    out << "  export type TextureHandle = bigint & { readonly [ResourceBrand]: \"Texture\" };\n";
    out << "  export type MaterialHandle = bigint & { readonly [ResourceBrand]: \"Material\" };\n";
    out << "  export type BufferHandle = bigint & { readonly [ResourceBrand]: \"Buffer\" };\n";
    out << "  export const NULL_ENTITY: EntityId;\n\n";

    out << "  export type Phase = \"Begin\" | \"PreGame\" | \"Physics\" | \"PostGame\" | \"Publish\";\n";
    out << "  export type Lifetime = \"static\" | \"load\" | \"dynamic\";\n";
    out << "  export interface FieldToken<K extends string, V, C> { readonly __kindName: K; readonly __value?: V; readonly __col?: C; }\n";
    out << "  export function f32(fallback?: number): FieldToken<\"f32\", number, Float32Array>;\n";
    out << "  export function f64(fallback?: number): FieldToken<\"f64\", number, Float64Array>;\n";
    out << "  export function i32(fallback?: number): FieldToken<\"i32\", number, Int32Array>;\n";
    out << "  export function bool(fallback?: boolean): FieldToken<\"bool\", boolean, Uint8Array>;\n";
    out << "  export function vec2(fallback?: [number, number]): FieldToken<\"vec2\", [number, number], Float32Array>;\n";
    out << "  export function vec3(fallback?: [number, number, number]): FieldToken<\"vec3\", [number, number, number], Float32Array>;\n";
    out << "  export function vec4(fallback?: [number, number, number, number]): FieldToken<\"vec4\", [number, number, number, number], Float32Array>;\n";
    out << "  export function entity(fallback?: EntityId): FieldToken<\"entity\", EntityId, BigUint64Array>;\n";
    out << "  export function str(fallback?: string): FieldToken<\"string\", string, string[]>;\n\n";

    out << "  export type ComponentSchema = Record<string, FieldToken<string, unknown, unknown>>;\n";
    out << "  export interface ComponentRef<N extends string = string, S extends ComponentSchema = ComponentSchema> {\n";
    out << "    readonly name: N;\n";
    out << "    readonly __kind: \"component\";\n";
    out << "    readonly __schema?: S;\n";
    out << "  }\n";
    out << "  export interface CoreComponentRef<N extends string, Tag extends string> {\n";
    out << "    readonly name: N;\n";
    out << "    readonly __coreTag: Tag;\n";
    out << "  }\n";
    out << "  export type TransformRef = CoreComponentRef<\"core.Transform\", \"Transform\">;\n";
    out << "  export type MeshInstanceRef = CoreComponentRef<\"core.MeshInstance\", \"MeshInstance\">;\n";
    out << "  export type CanvasRef = CoreComponentRef<\"core.Canvas\", \"Canvas\">;\n";
    out << "  export type LightRef = CoreComponentRef<\"core.Light\", \"Light\">;\n";
    out << "  export type LensRef = CoreComponentRef<\"core.Lens\", \"Lens\">;\n";
    out << "  export type PoseRef = CoreComponentRef<\"core.Pose\", \"Pose\">;\n";
    out << "  export type BoneRef = CoreComponentRef<\"core.Bone\", \"Bone\">;\n";
    out << "  export type AnyCoreRef = TransformRef | MeshInstanceRef | CanvasRef | LightRef | LensRef | PoseRef | BoneRef;\n";
    out << "  export type AnyComponentRef = ComponentRef<string, ComponentSchema> | AnyCoreRef;\n";
    out << "  export type QueryableRef = AnyComponentRef;\n";
    out << "  export type ComponentInit<S extends ComponentSchema> = {\n";
    out << "    [K in keyof S]?: S[K] extends FieldToken<string, infer V, unknown> ? V : never;\n";
    out << "  };\n";
    out << "  export type ComponentColumns<S extends ComponentSchema> = {\n";
    out << "    readonly [K in keyof S]: S[K] extends FieldToken<string, unknown, infer C> ? C : never;\n";
    out << "  };\n";
    out << "  export type ShortName<N extends string> = N extends `${string}.${infer R}` ? ShortName<R> : N;\n";
    out << "  export type UnionToIntersection<U> = (U extends unknown ? (k: U) => void : never) extends ((k: infer I) => void) ? I : never;\n";
    out << "  export function defineComponent<const N extends string, const S extends ComponentSchema>(name: N, schema: S): ComponentRef<N, S>;\n";
    out << "  export type AnyEventRef = EventRef<string, ComponentSchema>;\n";
    emitEventsDts(out);
    emitOutsideDts(out);
    emitAssetLoadingDts(out);
    emitScenesDts(out);
    emitNetDts(out);
    emitStateDts(out);
    emitPackageDts(out);

    emitLibraryDts(out);
    emitComponentDts(out);
    emitInputDts(out, services.actions);
    emitContextDts(out);
    emitRayDts(out);
    emitGpuReadDts(out);
    out << "  export type VertexAttributeFormat = \"f32\" | \"f16\" | \"u8norm\" | \"u16\" | \"u32\";\n";
    out << "  export interface VertexStreamDesc { stride: number; }\n";
    out << "  export interface VertexAttributeDesc { name: string; format: VertexAttributeFormat; components: 1 | 2 | 3 | 4; offset: number; stream?: number; }\n";
    out << "  export interface VertexLayoutDesc { streams: readonly VertexStreamDesc[]; attributes: readonly VertexAttributeDesc[]; }\n";
    out << "  export interface CustomAttributeDesc { data: ArrayBufferView; format?: VertexAttributeFormat; components: 1 | 2 | 3 | 4; }\n";
    out << "  /** Indices [first, first + count) are drawn with MeshInstance.materials[slot]. */\n";
    out << "  export interface SubmeshDesc { first: number; count: number; slot: number; }\n";
    out << "  /** Two indices per line, one per point. MaterialDesc.lineWidth and pointSize size them. Light comes from normals, which default to +Y for both, so unlit materials suit them. */\n";
    out << "  export type MeshTopology = \"triangles\" | \"lines\" | \"points\";\n";
    out << "  /** uvs1 is a second set of texture coordinates; textures choose it with { texture, uv: 1 }. */\n";
    out << R"(  /** Which joints of a pose move each vertex. joints and weights have as many numbers for every vertex, 4 for example; the weights of a vertex are made to add up to 1.
      joints counts in binds, which names joints of the pose; without it they are the joints themselves. inverse has 12 numbers for each of binds, its axes and its
      place: from the mesh to the joint, at rest. gen.rig works it out for you. */
  export interface MeshSkinDesc { joints: Uint16Array | Uint8Array | Uint32Array | readonly number[]; weights: Float32Array | readonly number[]; binds?: Uint32Array | readonly number[]; inverse?: Float32Array | readonly number[]; }
  /** Another shape: how far each vertex moves when it is there in full, from vertex number first on. channel is its place in the morphs of a pose; its number by default. Normals are worked out when left out. */
  export interface MeshMorphDesc { name?: string; channel?: number; first?: number; positions: Float32Array | readonly number[]; normals?: Float32Array | readonly number[]; tangents?: Float32Array | readonly number[]; }
  /** A joint at rest, relative to its parent, which comes before it and is given by name or number. */
  export interface JointDesc extends TransformData { name: string; parent?: string | number | null; }
  /** What moves one property of a joint, or how much of a shape is there. times grow, in seconds; values has 3 numbers for each time, 4 for a rotation and 1 for a shape,
      and three times as many for "cubic": the slope that arrives, the value and the slope that leaves. */
  export type TrackDesc = { times: Float32Array | readonly number[]; values: Float32Array | readonly number[]; interpolation?: "linear" | "step" | "cubic" }
    & ({ joint: string | number; property: "position" | "rotation" | "scale"; morph?: undefined } | { morph: string; joint?: undefined; property?: undefined });
  export interface ClipDesc { name: string; /** Up to the last key by default. */ seconds?: number; tracks: readonly TrackDesc[]; }
)";
    out << "  export interface StandardMeshDesc { name?: string; positions: Float32Array | number[]; indices: Uint32Array | Uint16Array | number[]; topology?: MeshTopology; normals?: Float32Array | number[]; uvs?: Float32Array | number[]; uvs1?: Float32Array | number[]; colors?: Float32Array | number[]; tangents?: Float32Array | number[]; submeshes?: readonly SubmeshDesc[]; attributes?: Record<string, CustomAttributeDesc>; skin?: MeshSkinDesc; morphs?: readonly MeshMorphDesc[]; }\n";
    out << "  export interface LayoutMeshDesc { name?: string; layout: VertexLayoutDesc; streams: readonly ArrayBufferView[]; vertexCount: number; indices: Uint32Array | Uint16Array | number[]; topology?: MeshTopology; submeshes?: readonly SubmeshDesc[]; skin?: MeshSkinDesc; morphs?: readonly MeshMorphDesc[]; }\n";
    out << "  export type MeshDesc = StandardMeshDesc | LayoutMeshDesc;\n";
    out << "  export interface MeshUpdateDesc { vertices?: { offset: number; data: ArrayBufferView; stream?: number }; indices?: { offset: number; data: ArrayBufferView }; }\n";
    out << "  export type PixelFormat = " << render::nameUnion<render::PixelFormat>() << ";\n";
    out << "  export type TextureDimension = " << render::nameUnion<render::TextureDimension>() << ";\n";
    out << "  export type TextureKind = " << render::nameUnion<render::TextureKind>() << ";\n";
    out << "  export type TextureUsageFlag = " << render::nameUnion<render::TextureUsage>() << ";\n";
    out << "  /** Between the texels of a picture: smooth, blocks, or \"crisp\": blocks close up and smooth far away, for pixel art in 3D. */\n  export type FilterMode = " << render::nameUnion<render::Filter>() << ";\n";
    out << "  export type WrapMode = " << render::nameUnion<render::Wrap>() << ";\n";
    out << "  /** One mode, or [horizontal, vertical]. */\n";
    out << "  export type WrapInput = WrapMode | readonly [WrapMode, WrapMode];\n";
    out << "  /** mipmaps: smaller versions made at upload for surfaces far away; by default for linear rgba8 textures only. */\n";
    out << "  export interface TextureDesc { name?: string; width: number; height: number; pixels?: ArrayBufferView; format?: PixelFormat; dimension?: TextureDimension; layers?: number; /** Of a \"3d\" texture. */ depth?: number; usage?: readonly TextureUsageFlag[]; filter?: FilterMode; wrap?: WrapInput; mipmaps?: boolean; srgb?: boolean; }\n";
    out << "  export type BufferUsageFlag = " << render::nameUnion<render::BufferUsage>() << ";\n";
    out << "  export interface BufferDesc { name?: string; size?: number; data?: ArrayBufferView; usage: readonly BufferUsageFlag[]; }\n";
    out << "  /** What a mode makes of a colour c with alpha a over what is there (d): alpha c*a + d*(1-a); additive c*a + d; multiply c*d; premultiplied c + d*(1-a); mask like opaque, without the pixels under alphaCutoff. */\n";
    out << "  export type BlendMode = " << render::nameUnion<render::BlendMode>() << ";\n";
    out << "  export type CullMode = " << render::nameUnion<render::CullMode>() << ";\n";
    out << "  export type BlendFactor = " << render::nameUnion<render::BlendFactor>() << ";\n";
    out << "  export type BlendOp = " << render::nameUnion<render::BlendOp>() << ";\n";
    out << "  /** source * src (op) target * dst; op is \"add\" by default, \"min\" and \"max\" leave the factors out. */\n";
    out << "  export interface BlendPart { src: BlendFactor; dst: BlendFactor; op?: BlendOp; }\n";
    out << "  /** alpha is like color by default. */\n";
    out << "  export type BlendInput = BlendMode | { color: BlendPart; alpha?: BlendPart; };\n";
    out << "  export type CompareName = " << render::nameUnion<render::CompareOp>() << ";\n";
    out << "  export type StencilOp = " << render::nameUnion<render::StencilOp>() << ";\n";
    out << "  /** A number from 0 to 255 at each pixel, 0 at the start of a frame. Draws where (reference & readMask) compare (stored & readMask) and then changes it: fail where that is not so, depthFail behind something, pass where it draws. */\n";
    out << "  export interface StencilDesc { compare?: CompareName; reference?: number; readMask?: number; writeMask?: number; fail?: StencilOp; depthFail?: StencilOp; pass?: StencilOp; }\n";
    out << "  export interface PolygonOffsetDesc { factor?: number; units?: number; }\n";
    out << "  export type UniformTypeName = " << render::nameUnion<render::UniformType>() << ";\n";
    out << "  export type UniformValueInput = number | boolean | readonly number[]\n";
    out << "    | { type: \"float\" | \"int\" | \"uint\"; value: number }\n";
    out << "    | { type: \"bool\"; value: boolean }\n";
    out << "    | { type: \"vec2\" | \"vec3\" | \"vec4\" | \"ivec2\" | \"ivec4\" | \"uvec2\" | \"uvec4\" | \"mat3\" | \"mat4\"; value: readonly number[] };\n";
    out << "  export type TextureBindingInput = TextureHandle | { texture: TextureHandle; filter?: FilterMode; wrap?: WrapInput; };\n";
    out << "  export type ShaderModeName = " << render::nameUnion<render::ShaderMode>() << ";\n";
    out << "  export type ShaderHookName = " << render::nameUnion<render::ShaderHook>() << ";\n";
    out << R"(  /**
   * Slang code. What it defines depends on the mode:
   * - "hooks" (materials that keep instancing, shadows, IBL and picking): the functions named in `hooks`.
   *   Three of them serve the scene instead of a material: "fog" and "sky" through setAtmosphere, and "output",
   *   Outputs output(Surface s, SurfaceContext ctx), through a pass with renderScene. It says what the pass keeps of
   *   every surface it draws; shadedColor(s) there is the colour the scene shows, standardLighting(s) the engine's light.
   *   The scene's own colour is light and never below 0: keep marks and negative numbers in a target of your own this way.
   * - "pass" (full-screen passes and renderTexture): float4 effect(float2 uv).
   * - "compute": [shader("compute")] csMain. "raw": vsMain and fsMain, where y = 1 of a position is the top of the picture; each of
   *   both calls bindMaterial(0u) before it reads an input.
   * Inputs appear as u.<uniform>, sample_<texture>(uv), sampleLevel_<texture>(uv, lod), load_<texture>(int2 texel, mip),
   * extent_<texture>(), buffer_<name> and attr_<name>.
   */
)";
    out << "  /** [\"ramp\"], or { sky: \"cube\", noise: \"3d\", ids: \"uint2d\" } where a texture is not an ordinary one. Then sample_sky takes a direction, sample_noise a float3, load_ids gives uint4. */\n";
    out << "  export type ShaderOutputType = \"float\" | \"vec2\" | \"vec4\" | \"int\" | \"ivec2\" | \"ivec4\" | \"uint\" | \"uvec2\" | \"uvec4\";\n";
    out << "  export type ShaderTextures = readonly string[] | Record<string, TextureKind>;\n";
    out << "  export interface ShaderDesc { name: string; code: string; params?: readonly string[]; mode?: ShaderModeName; hooks?: readonly ShaderHookName[]; uniforms?: Record<string, UniformTypeName>; textures?: ShaderTextures; buffers?: readonly string[]; attributes?: readonly string[]; storageTextures?: ShaderTextures; outputs?: Record<string, ShaderOutputType>;\n    /** The vertex hook looks the same on the coarser levels of a mesh, so far away they may be drawn. */ levels?: boolean; }\n";
    out << R"(  /** Where a material texture reads: uv = offset + rotation(scale * uv). uv picks the mesh's uvs (0) or uvs1 (1); rotation is in radians. */
  export interface MaterialTextureDesc { texture: TextureHandle; uv?: 0 | 1; offset?: [number, number]; scale?: [number, number]; rotation?: number; }
  export type MaterialTextureInput = TextureHandle | MaterialTextureDesc | null;
  export interface MaterialDesc {
    name?: string;
    /** Starts from everything this material has, and the other fields change it: give imported materials a shader of your
        own, or replaceMaterial(m, { from: m, uniforms: { heat: 1 } }) to change one value. A texture of null is taken away. */
    from?: MaterialHandle;
    baseColor?: [number, number, number, number]; baseTexture?: MaterialTextureInput;
    normalTexture?: MaterialTextureInput; normalScale?: number;
    /** Metallic is 0 and roughness 1 by default. The texture multiplies them: green is roughness, blue is metallic. */
    metallic?: number; roughness?: number; metallicRoughnessTexture?: MaterialTextureInput;
    occlusionTexture?: MaterialTextureInput; occlusionStrength?: number;
    emissive?: [number, number, number]; emissiveTexture?: MaterialTextureInput;
    /** Reflection of surfaces that are not metal: index of refraction (1.5), strength (1, texture alpha) and tint. */
    ior?: number; specular?: number; specularTexture?: MaterialTextureInput;
    specularColor?: [number, number, number]; specularColorTexture?: MaterialTextureInput;
    /** A clear lacquer over the surface, 0 (none) to 1. Textures: red is strength, green is roughness. */
    clearcoat?: number; clearcoatTexture?: MaterialTextureInput;
    clearcoatRoughness?: number; clearcoatRoughnessTexture?: MaterialTextureInput;
    clearcoatNormalTexture?: MaterialTextureInput; clearcoatNormalScale?: number;
    /** The soft shine of cloth such as velvet, strongest where the surface turns away: black for none, roughness 0.5. The roughness texture uses alpha. */
    sheenColor?: [number, number, number]; sheenColorTexture?: MaterialTextureInput;
    sheenRoughness?: number; sheenRoughnessTexture?: MaterialTextureInput;
    /** Highlights stretched in one direction, as on brushed metal, hair and vinyl records: 0 (round) to 1. The direction is that of growing u,
        turned counter-clockwise by anisotropyRotation in radians. Texture: red and green are a direction (0.5 is none), blue is strength. */
    anisotropy?: number; anisotropyRotation?: number; anisotropyTexture?: MaterialTextureInput;
    /** The colours of soap bubbles, oil and beetles, from a thin film: 0 (none) to 1; its texture uses red. The thickness is in nanometres (400); with
        a texture, [from, to] for green from black to white ([100, 400]). iridescenceIor is that of the film (1.3). */
    iridescence?: number; iridescenceTexture?: MaterialTextureInput; iridescenceIor?: number;
    iridescenceThickness?: number | [number, number]; iridescenceThicknessTexture?: MaterialTextureInput;
    /** Pixels, for meshes made of points. */
    pointSize?: number;
    /** Pixels, for meshes made of lines, at most what the graphics card draws (often 64, sometimes 1); a capture's "limits" says when it was less. */
    lineWidth?: number;
    unlit?: boolean; doubleSided?: boolean; alpha?: "opaque" | "mask" | "blend"; cutoff?: number;
    blend?: BlendInput; depthTest?: boolean; depthWrite?: boolean; cull?: CullMode; polygonOffset?: PolygonOffsetDesc;
    /** Channels that are written, "rgba" by default; "" draws nothing but depth and stencil. */
    channels?: string;
    /** "lessEqual" by default; "greater" shows only what is hidden. */
    depthCompare?: CompareName;
    stencil?: StencilDesc;
    displacementBounds?: [number, number, number]; params?: [number, number, number, number];
    shader?: string; uniforms?: Record<string, UniformValueInput>; textures?: Record<string, TextureBindingInput>; buffers?: Record<string, BufferHandle>;
  }
)";
    emitPipelineDts(out);
    emitRenderSettingsDts(out);
    emitDebugDts(out);
    emitStepContextDts(out);
    out << "  export interface SystemDesc {\n";
    out << "    name: string; phase?: Phase;\n";
    out << "    reads?: readonly (AnyComponentRef | AnyEventRef | string)[]; writes?: readonly (AnyComponentRef | AnyEventRef | string)[];\n";
    out << "    /** Systems of the same phase; \"name?\" is for one that may not be there, such as one of an optional package. */\n";
    out << "    after?: readonly string[]; before?: readonly string[];\n";
    out << "    run(ctx: StepContext): void;\n";
    out << "  }\n";
    out << "  export function defineSystem(desc: SystemDesc): void;\n"
           "  /** Compiles a shader before the first step and gives its name for materials, passes and atmospheres. `haniya build` compiles it into the\n"
           "      release, with every fog and output hook it can be drawn with. Files in Shaders/ are defined by themselves. */\n"
           "  export function defineShader(desc: ShaderDesc): string;\n\n";
    emitTestingDts(out);

    out << "  export interface ContentNode { readonly key: string; readonly op: string; }\n";
    out << "  export interface AssetOptions {\n"
           "    /** \"static\" (the default) is made once by `haniya build`; \"load\" when the game starts; \"dynamic\" follows the game. */\n"
           "    lifetime?: Lifetime;\n"
           "    seed?: Seed64;\n"
           "    member?: string[];\n"
           "    /** Project files the generator reads, such as \"Data/map.txt\". */\n"
           "    files?: string[];\n"
           "    /** Keeps it out of memory until ctx.assets.load asks for it. A generator with lifetime \"load\" runs then, on another processor core. */\n"
           "    onDemand?: boolean;\n"
           "  }\n"
           "  /** What generator.readModel returns. nodes are as in ModelInfo, materials are the names for the slots of a mesh. */\n"
           "  export interface ModelGeometry extends Pick<ModelInfo, \"nodes\" | \"bounds\"> { readonly meshes: readonly { readonly key: string; readonly name: string; readonly mesh: ReadMesh; readonly materials: string[] }[]; }\n"
           "  /** What a generator function may read besides its own code. With lifetime \"static\" the clock, Math.random and files that are not declared are errors. */\n"
           "  export interface GeneratorContext {\n"
           "    readonly seed: bigint;\n"
           "    /** Files named in the files option. */\n"
           "    readText(path: string): string;\n"
           "    readBytes(path: string): Uint8Array;\n"
           "    /** The geometry of a model file, to build on: grass on a terrain from Blender, or a wall with a new window. The options are those of asset.model. Its\n"
           "        materials and pictures come with asset.model; name only the model in the files option, not what it refers to. */\n"
           "    readModel(path: string, opts?: Pick<ModelFileOptions, \"scale\" | \"origin\" | \"missing\">): ModelGeometry;\n"
           "    /** The seed of this run of the game. Not with lifetime \"static\". */\n"
           "    readonly sessionSeed: bigint;\n"
           "    /** The step in which a reload runs the generator. Only with lifetime \"dynamic\". */\n"
           "    readonly tick: number;\n"
           "  }\n";
    out << "  export interface ContentGroup { readonly path: string[]; add(key: string, node: ContentNode): ContentNode; }\n";
    out << "  export function defineAsset(key: string, nodeOrFn: ContentNode | ((generator: GeneratorContext) => ContentNode), opts?: AssetOptions): ContentNode;\n";
    out << "  export function group(path?: string | string[]): ContentGroup;\n";
    out << "  /** x, y pairs in one array, or a list of points. The first ring is the outline, the others are holes. */\n";
    out << "  export type Ring = readonly number[] | Float32Array | readonly ReadonlyVec2[];\n";
    emitOperatorsDts(out, registry);
    emitGeometryDts(out, registry);
    emitAssetDts(out);
    emitSceneDts(out);
    emitBakeDts(out);
    emitGpuDts(out, services.gpuOperators);
    out << "  export const ext: {\n";
    {
        for (const auto& fn : services.nativeFunctions) {
            const std::string sig = fn.dtsSig.empty() ? "(...args: unknown[]) => unknown" : fn.dtsSig;
            out << "    readonly " << tsPropName(fn.name) << ": " << sig << ";\n";
        }
    }
    out << "  };\n";
    out << "}\n";

    if (active && !active->components.empty()) {
        out << "\n// Active project components\n";
        for (const auto& c : active->components) {
            out << "// Component " << c.name << " {\n";
            for (const auto& f : c.fields)
                out << "//   " << f.name << ": " << tsValueType(f.kind) << " (" << tsColumnType(f.kind) << ");\n";
            out << "// }\n";
        }
    }
    return out.str();
}

}  // namespace

std::string tsPropName(std::string_view s) {
    if (isJsIdent(s)) return std::string(s);
    return nlohmann::json(std::string(s)).dump();
}

std::string buildBuiltinDts(const content::Registry& registry) { return buildModuleDts(registry, {}, nullptr); }
std::string buildDtsFor(const content::Registry& registry, const Services& services) {
    return buildModuleDts(registry, services, nullptr);
}
std::string buildHostDts(const Host::Impl& impl) {
    return buildModuleDts(impl.registry, impl.services, impl.active.get());
}

std::string buildDescribeJson(const Host::Impl& impl, const Host::Compiled& compiled) {
    using Json = nlohmann::json;
    Json doc;
    doc["runtime"] = "quickjs-ng";
    doc["entry"] = impl.active ? impl.active->entry : "";
    doc["compiled"] = {{"functions", compiled.functions}, {"returns", compiled.returns}, {"stopped", compiled.stopped}};
    doc["reloads"] = impl.reloads;
    doc["budget"] = {
        {"memory", impl.budget.memory},
        {"maxStack", impl.budget.maxStack},
        {"loadMegaOps", impl.budget.loadInterrupts / Budget::checksPerMegaOp},
        {"stepMegaOps", impl.budget.interrupts / Budget::checksPerMegaOp},
        {"log", impl.budget.log}
    };
    Json work{{"packed", impl.work.packed}};
    for (const auto lifetime : {content::Lifetime::Static, content::Lifetime::Load, content::Lifetime::Dynamic})
        work[std::string(content::lifetimeName(lifetime))] = {{"generators", impl.work.generators[std::size_t(lifetime)]}, {"evaluated", impl.work.evaluated[std::size_t(lifetime)]}};
    doc["content"] = std::move(work);
    doc["modules"] = Json::array();
    doc["components"] = Json::array();
    doc["events"] = Json::array();
    doc["systems"] = Json::array();
    doc["generators"] = Json::array();
    doc["onDemand"] = Json::array();  // Assets that ctx.assets.load brings in.
    if (impl.active) {
        for (const auto& s : impl.active->sources) doc["modules"].push_back(s.path);
        for (const auto& c : impl.active->components) {
            Json fields = Json::array();
            for (const auto& f : c.fields) {
                fields.push_back({{"name", f.name}, {"kind", kindName(f.kind)}, {"column", tsColumnType(f.kind)}});
            }
            doc["components"].push_back({{"name", c.name}, {"module", c.module}, {"fields", std::move(fields)}});
        }
        for (const auto& event : impl.active->events) {
            Json fields = Json::array();
            for (const auto& f : event.fields) fields.push_back({{"name", f.name}, {"kind", kindName(f.kind)}});
            doc["events"].push_back({{"name", event.name}, {"module", event.module}, {"fields", std::move(fields)},
                                     {"native", !impl.ownEvents.contains(event.name)}});
        }
        for (const auto& s : impl.active->systems) {
            doc["systems"].push_back({
                {"name", s.desc.name}, {"module", s.desc.module}, {"location", s.desc.location},
                {"phase", world::phaseName(s.desc.phase)},
                {"reads", s.desc.reads}, {"writes", s.desc.writes},
                {"after", s.desc.after}, {"before", s.desc.before}
            });
        }
        if (impl.active->contentGraph) {
            for (const auto& node : impl.active->contentNodes)
                if (node.onDemand && !node.internal) doc["onDemand"].push_back({{"key", node.key}, {"loaded", impl.active->contentGraph->products().contains(node.key)}});
            for (const auto& [key, p] : impl.active->contentGraph->products()) {
                if (p.internal) continue;
                Json losses = Json::array();
                if (p.losses) for (const auto& loss : *p.losses) losses.push_back({{"where", loss.where}, {"what", loss.what}});
                doc["generators"].push_back({
                    {"key", key}, {"id", p.id.text()}, {"kind", p.kind()},
                    {"lifetime", content::lifetimeName(p.lifetime)},
                    {"recipe", base::hex(p.recipe)}, {"digest", base::hex(p.fingerprint)},
                    {"memberPath", p.memberPath}, {"losses", std::move(losses)}
                });
            }
        }
    }
    Json ops = Json::object();
    for (const auto& [name, op] : impl.registry.operators()) {
        if (op.category == "scene") continue;
        ops[name] = {{"version", op.version}, {"inputs", op.inputs}, {"maxInputs", op.more ? Json(nullptr) : Json(op.maxInputs.value_or(op.inputs))},
                     {"inputKinds", op.inputKinds}, {"inputNames", op.inputNames}, {"output", op.outputKind}, {"owner", op.owner},
                     {"category", op.category}, {"summary", op.summary}, {"geometry", content::Registry::immediate(op)}};
    }
    doc["operators"] = std::move(ops);
    doc["assetFormats"] = Json::object();
    for (const auto& f : impl.services.assetFormats) doc["assetFormats"][f.kind][f.name] = f.extensions;
    Json nativeFns = Json::array();
    for (const auto& fn : impl.services.nativeFunctions) {
        nativeFns.push_back({{"name", fn.name}, {"signature", fn.dtsSig}});
    }
    doc["nativeFunctions"] = std::move(nativeFns);
    const auto kinds = [](const std::vector<render::ShaderTexture>& list) {
        Json out = Json::object();
        for (const auto& t : list) out[t.name] = render::nameOf(t.kind);
        return out;
    };
    doc["gpuOperators"] = Json::array();
    for (const auto& s : impl.services.gpuOperators) {
        Json uniforms = Json::object(), outputs = Json::object();
        for (const auto& u : s.uniforms) uniforms[u.name] = render::nameOf(u.type);
        for (const auto& o : s.outputs) outputs[o.name] = render::nameOf(o.type);
        doc["gpuOperators"].push_back({{"name", s.name}, {"mode", render::nameOf(s.mode)}, {"uniforms", std::move(uniforms)},
                                       {"textures", kinds(s.textures)}, {"buffers", s.buffers}, {"storageTextures", kinds(s.storageTextures)}, {"outputs", std::move(outputs)}});
    }
    return doc.dump();
}

}  // namespace haniya::script
