#include "Internal.hpp"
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

std::string tsPropName(std::string_view s) {
    if (isJsIdent(s)) return std::string(s);
    return nlohmann::json(std::string(s)).dump();
}

void emitOperatorsDts(std::ostringstream& out, const content::Registry& registry) {
    out << "  export interface NodeOptions extends AssetOptions { key?: string; }\n";
    out << "  export const gen: {\n";
    for (const auto& [name, op] : registry.operators()) {
        std::ostringstream params;
        params << "NodeOptions";
        const bool hasFields = !op.defaults.empty() || !op.stringDefaults.empty() ||
                               !op.arrayDefaults.empty() || op.contours || op.optionalContours;
        if (hasFields) {
            params << " & { ";
            for (const auto& [k, v] : op.defaults) { (void)v; params << tsPropName(k) << "?: number; "; }
            for (const auto& [k, v] : op.stringDefaults) { (void)v; params << tsPropName(k) << "?: string; "; }
            for (const auto& [k, v] : op.arrayDefaults) { (void)v; params << tsPropName(k) << "?: readonly number[]; "; }
            if (op.contours || op.optionalContours) params << "rings?: readonly (readonly number[])[]; ";
            params << "}";
        }
        out << "    " << tsPropName(name) << "(";
        if (op.maxInputs && *op.maxInputs > op.inputs) {
            out << "...args: (ContentNode | (" << params.str() << "))[]";
        } else {
            for (std::size_t i = 0; i < op.inputs; ++i) {
                if (i) out << ", ";
                out << "in" << i << ": ContentNode";
            }
            if (op.inputs) out << ", ";
            out << "params?: " << params.str() << ", opts?: NodeOptions";
        }
        out << "): ContentNode;\n";
    }
    out << "  };\n";
}

std::string buildModuleDts(const content::Registry& registry,
                           const std::vector<NativeFunction>* nativeFns,
                           const Instance* active) {
    std::ostringstream out;
    out << "// Generated from single-source Engine/Script/Schema.cpp. Do not hand-edit.\n";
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
    out << "  export type AnyCoreRef = TransformRef | MeshInstanceRef | CanvasRef | LightRef | LensRef;\n";
    out << "  export type AnyComponentRef = ComponentRef<string, ComponentSchema> | AnyCoreRef;\n";
    out << "  export type QueryableRef = ComponentRef<string, ComponentSchema> | TransformRef;\n";
    out << "  export type ComponentInit<S extends ComponentSchema> = {\n";
    out << "    [K in keyof S]?: S[K] extends FieldToken<string, infer V, unknown> ? V : never;\n";
    out << "  };\n";
    out << "  export type ComponentColumns<S extends ComponentSchema> = {\n";
    out << "    readonly [K in keyof S]: S[K] extends FieldToken<string, unknown, infer C> ? C : never;\n";
    out << "  };\n";
    out << "  export type ShortName<N extends string> = N extends `${string}.${infer R}` ? ShortName<R> : N;\n";
    out << "  export type UnionToIntersection<U> = (U extends unknown ? (k: U) => void : never) extends ((k: infer I) => void) ? I : never;\n";
    out << "  export interface TransformColumns { readonly position: Float32Array; readonly rotation: Float32Array; readonly scale: Float32Array; }\n";
    out << "  type QueryEntry<R> = R extends TransformRef\n";
    out << "    ? { readonly Transform: TransformColumns; readonly \"core.Transform\": TransformColumns }\n";
    out << "    : R extends ComponentRef<infer N, infer S>\n";
    out << "      ? (ShortName<N> extends N\n";
    out << "          ? { readonly [K in N]: ComponentColumns<S> }\n";
    out << "          : { readonly [K in ShortName<N>]: ComponentColumns<S> } & { readonly [K in N]: ComponentColumns<S> })\n";
    out << "      : never;\n";
    out << "  export type QueryBatch<T extends readonly QueryableRef[]> =\n";
    out << "    { readonly count: number; readonly entities: BigUint64Array } & UnionToIntersection<QueryEntry<T[number]>>;\n";
    out << "  export function defineComponent<const N extends string, const S extends ComponentSchema>(name: N, schema: S): ComponentRef<N, S>;\n\n";

    out << "  export interface TransformData { position?: [number, number, number]; rotation?: [number, number, number, number]; scale?: [number, number, number]; }\n";
    out << "  export interface MeshInstanceData { mesh: MeshHandle; material?: MaterialHandle; materials?: MaterialHandle[]; tint?: [number, number, number, number]; layers?: number; castShadows?: boolean; pickable?: boolean; }\n";
    out << "  export type MeshInstancePatch = Partial<MeshInstanceData>;\n";
    out << "  export interface CanvasData { layer?: number; order?: number; scissor?: [number, number, number, number] | null; }\n";
    out << "  export interface LightData { kind?: \"directional\" | \"point\" | \"spot\"; color?: [number, number, number]; intensity?: number; range?: number; inner?: number; outer?: number; castShadows?: boolean; }\n";
    out << "  export interface LensData { orthographic?: boolean; fovY?: number; height?: number; near?: number; far?: number; order?: number; layers?: number; viewport?: [number, number, number, number]; }\n";
    out << "  export const Transform: TransformRef;\n";
    out << "  export const MeshInstance: MeshInstanceRef;\n";
    out << "  export const Canvas: CanvasRef;\n";
    out << "  export const Light: LightRef;\n";
    out << "  export const Lens: LensRef;\n\n";

    out << "  export interface InputView {\n";
    out << "    readonly width: number; readonly height: number;\n";
    out << "    readonly logicalWidth: number; readonly logicalHeight: number;\n";
    out << "    readonly dpiScale: number; readonly focused: boolean;\n";
    out << "    readonly mouseX: number; readonly mouseY: number;\n";
    out << "    readonly mouseDx: number; readonly mouseDy: number;\n";
    out << "    readonly wheelX: number; readonly wheelY: number; readonly text: string;\n";
    out << "    keyDown(scancode: number): boolean; keyPressed(scancode: number): boolean; keyReleased(scancode: number): boolean;\n";
    out << "    mouseDown(button: number): boolean; mousePressed(button: number): boolean; mouseReleased(button: number): boolean;\n";
    out << "  }\n";
    out << "  export interface TextStyle { size?: number; align?: \"left\" | \"center\" | \"right\"; lineHeight?: number; maxWidth?: number; }\n";
    out << "  export interface TextMetrics { width: number; height: number; lines: number; missing: number; }\n";
    out << "  export interface LabelDesc extends TextStyle { text: string; color?: [number, number, number, number]; layers?: number; pickable?: boolean; }\n";
    out << "  export type VertexAttributeFormat = \"f32\" | \"f16\" | \"u8norm\" | \"u16\" | \"u32\";\n";
    out << "  export interface VertexStreamDesc { stride: number; }\n";
    out << "  export interface VertexAttributeDesc { name: string; format: VertexAttributeFormat; components: 1 | 2 | 3 | 4; offset: number; stream?: number; }\n";
    out << "  export interface VertexLayoutDesc { streams: readonly VertexStreamDesc[]; attributes: readonly VertexAttributeDesc[]; }\n";
    out << "  export interface CustomAttributeDesc { data: ArrayBufferView; format?: VertexAttributeFormat; components: 1 | 2 | 3 | 4; }\n";
    out << "  export interface StandardMeshDesc { name?: string; positions: Float32Array | number[]; indices: Uint32Array | Uint16Array | number[]; normals?: Float32Array | number[]; uvs?: Float32Array | number[]; colors?: Float32Array | number[]; attributes?: Record<string, CustomAttributeDesc>; }\n";
    out << "  export interface LayoutMeshDesc { name?: string; layout: VertexLayoutDesc; streams: readonly ArrayBufferView[]; vertexCount: number; indices: Uint32Array | Uint16Array | number[]; }\n";
    out << "  export type MeshDesc = StandardMeshDesc | LayoutMeshDesc;\n";
    out << "  export interface MeshUpdateDesc { vertices?: { offset: number; data: ArrayBufferView; stream?: number }; indices?: { offset: number; data: ArrayBufferView }; }\n";
    out << "  export type PixelFormat = \"rgba8\" | \"r8\" | \"rg8\" | \"rgba16f\" | \"rgba32f\" | \"r16f\" | \"r32f\" | \"d32f\";\n";
    out << "  export type TextureDimension = \"2d\" | \"cube\" | \"2dArray\";\n";
    out << "  export type TextureUsageFlag = \"sampled\" | \"renderTarget\" | \"storage\" | \"transferSrc\" | \"transferDst\";\n";
    out << "  export interface TextureDesc { name?: string; width: number; height: number; pixels?: ArrayBufferView; format?: PixelFormat; dimension?: TextureDimension; layers?: number; usage?: readonly TextureUsageFlag[]; filter?: \"linear\" | \"nearest\"; wrap?: \"repeat\" | \"clamp\"; srgb?: boolean; }\n";
    out << "  export type BufferUsageFlag = \"uniform\" | \"storage\" | \"indirect\" | \"vertex\" | \"index\" | \"transferSrc\" | \"transferDst\";\n";
    out << "  export interface BufferDesc { name?: string; size?: number; data?: ArrayBufferView; usage: readonly BufferUsageFlag[]; }\n";
    out << "  export type BlendMode = \"opaque\" | \"mask\" | \"alpha\" | \"additive\" | \"multiply\" | \"premultiplied\";\n";
    out << "  export type CullMode = \"back\" | \"front\" | \"none\";\n";
    out << "  export interface PolygonOffsetDesc { factor?: number; units?: number; }\n";
    out << "  export type UniformTypeName = \"float\" | \"vec2\" | \"vec3\" | \"vec4\" | \"int\" | \"ivec2\" | \"ivec4\" | \"uint\" | \"uvec2\" | \"uvec4\" | \"bool\" | \"mat3\" | \"mat4\";\n";
    out << "  export type UniformValueInput = number | boolean | readonly number[]\n";
    out << "    | { type: \"float\" | \"int\" | \"uint\"; value: number }\n";
    out << "    | { type: \"bool\"; value: boolean }\n";
    out << "    | { type: \"vec2\" | \"vec3\" | \"vec4\" | \"ivec2\" | \"ivec4\" | \"uvec2\" | \"uvec4\" | \"mat3\" | \"mat4\"; value: readonly number[] };\n";
    out << "  export type TextureBindingInput = TextureHandle | { texture: TextureHandle; filter?: \"linear\" | \"nearest\"; wrap?: \"repeat\" | \"clamp\"; };\n";
    out << "  export type ShaderModeName = \"legacy\" | \"hooks\" | \"raw\" | \"compute\" | \"pass\";\n";
    out << "  export type ShaderHookName = \"vertex\" | \"surface\" | \"light\" | \"sky\" | \"fog\";\n";
    out << "  export interface ShaderDesc { name: string; code: string; params?: readonly string[]; mode?: ShaderModeName; hooks?: readonly ShaderHookName[]; uniforms?: Record<string, UniformTypeName>; textures?: readonly string[]; buffers?: readonly string[]; attributes?: readonly string[]; storageTextures?: readonly string[]; }\n";
    out << "  export interface MaterialDesc { name?: string; baseColor?: [number, number, number, number]; baseTexture?: TextureHandle; normalTexture?: TextureHandle; normalScale?: number; metallicRoughnessTexture?: TextureHandle; occlusionTexture?: TextureHandle; occlusionStrength?: number; emissiveTexture?: TextureHandle; emissive?: [number, number, number]; metallic?: number; roughness?: number; unlit?: boolean; doubleSided?: boolean; alpha?: \"opaque\" | \"mask\" | \"blend\"; blend?: BlendMode; depthTest?: boolean; depthWrite?: boolean; cull?: CullMode; polygonOffset?: PolygonOffsetDesc; displacementBounds?: [number, number, number]; cutoff?: number; params?: [number, number, number, number]; shader?: string; uniforms?: Record<string, UniformValueInput>; textures?: Record<string, TextureBindingInput>; buffers?: Record<string, BufferHandle>; }\n";
    emitPipelineDts(out);
    out << "  export interface StepContext {\n";
    out << "    readonly tick: bigint; readonly dt: number; readonly input: InputView;\n";
    out << "    query<const T extends readonly [QueryableRef, ...QueryableRef[]]>(components: T, fn: (batch: QueryBatch<T>) => void): void;\n";
    out << "    spawn(opts?: { member?: string | string[] }): EntityId;\n";
    out << "    destroy(entity: EntityId): void;\n";
    out << "    add(entity: EntityId, component: TransformRef, data?: TransformData): void;\n";
    out << "    add(entity: EntityId, component: MeshInstanceRef, data: MeshInstanceData): void;\n";
    out << "    add(entity: EntityId, component: CanvasRef, data?: CanvasData): void;\n";
    out << "    add(entity: EntityId, component: LightRef, data?: LightData): void;\n";
    out << "    add(entity: EntityId, component: LensRef, data?: LensData): void;\n";
    out << "    add<N extends string, S extends ComponentSchema>(entity: EntityId, component: ComponentRef<N, S>, data?: ComponentInit<S>): void;\n";
    out << "    set(entity: EntityId, component: TransformRef, data: TransformData): void;\n";
    out << "    set(entity: EntityId, component: MeshInstanceRef, data: MeshInstancePatch): void;\n";
    out << "    set(entity: EntityId, component: CanvasRef, data: CanvasData): void;\n";
    out << "    set(entity: EntityId, component: LightRef, data: LightData): void;\n";
    out << "    set(entity: EntityId, component: LensRef, data: LensData): void;\n";
    out << "    remove(entity: EntityId, component: AnyComponentRef): void;\n";
    out << "    setTransform(entity: EntityId, transform: TransformData): void;\n";
    out << "    setParent(child: EntityId, parent: EntityId | null): void;\n";
    out << "    parent(entity: EntityId): EntityId | null;\n";
    out << "    children(entity: EntityId): EntityId[];\n";
    out << "    alive(entity: EntityId): boolean;\n";
    out << "    random(stream?: string): number;\n";
    out << "    action(name: string): number; actionPressed(name: string): boolean;\n";
    out << "    metric(name: string, value: number): void;\n";
    out << "    measureText(text: string, style?: TextStyle): TextMetrics;\n";
    out << "    setLabel(entity: EntityId, desc: LabelDesc): void;\n";
    out << "    playSound(cue: string, opts?: { gain?: number; pan?: number }): void;\n";
    out << "    createMesh(desc: MeshDesc): MeshHandle;\n";
    out << "    updateMesh(handle: MeshHandle, patch: MeshUpdateDesc): void;\n";
    out << "    createTexture(desc: TextureDesc): TextureHandle;\n";
    out << "    replaceTexture(handle: TextureHandle, desc: TextureDesc): void;\n";
    out << "    createBuffer(desc: BufferDesc): BufferHandle;\n";
    out << "    updateBuffer(handle: BufferHandle, byteOffset: number, data: ArrayBufferView): void;\n";
    out << "    createMaterial(desc: MaterialDesc): MaterialHandle;\n";
    out << "    replaceMaterial(handle: MaterialHandle, desc: MaterialDesc): void;\n";
    out << "    compileShader(desc: ShaderDesc): void;\n";
    out << "    setAtmosphere(desc: AtmosphereDesc | null): void;\n";
    out << "    setRenderPipeline(desc: RenderPipelineDesc | null): void;\n";
    out << "    mesh(key: string): MeshHandle; material(key: string): MaterialHandle; texture(key: string): TextureHandle;\n";
    out << "  }\n";
    out << "  export interface SystemDesc {\n";
    out << "    name: string; phase?: Phase;\n";
    out << "    reads?: readonly (AnyComponentRef | string)[]; writes?: readonly (AnyComponentRef | string)[];\n";
    out << "    after?: readonly string[]; before?: readonly string[];\n";
    out << "    run(ctx: StepContext): void;\n";
    out << "  }\n";
    out << "  export function defineSystem(desc: SystemDesc): void;\n\n";

    out << "  export interface ContentNode { readonly key: string; readonly op: string; }\n";
    out << "  export interface AssetOptions { lifetime?: Lifetime; seed?: Seed64; member?: string[]; }\n";
    out << "  export interface ContentGroup { readonly path: string[]; add(key: string, node: ContentNode): ContentNode; }\n";
    out << "  export function defineAsset(key: string, nodeOrFn: ContentNode | (() => ContentNode), opts?: AssetOptions): ContentNode;\n";
    out << "  export function group(path?: string | string[]): ContentGroup;\n";
    emitOperatorsDts(out, registry);
    out << "  export const ext: {\n";
    if (nativeFns) {
        for (const auto& fn : *nativeFns) {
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

std::string buildBuiltinDts(const content::Registry& registry) { return buildModuleDts(registry, nullptr, nullptr); }
std::string buildDtsFor(const content::Registry& registry, const Services& services) {
    return buildModuleDts(registry, &services.nativeFunctions, nullptr);
}
std::string buildHostDts(const Host::Impl& impl) {
    return buildModuleDts(impl.registry, &impl.services.nativeFunctions, impl.active.get());
}

std::string buildDescribeJson(const Host::Impl& impl) {
    using Json = nlohmann::json;
    Json doc;
    doc["runtime"] = "quickjs-ng";
    doc["entry"] = impl.active ? impl.active->entry : "";
    doc["reloads"] = impl.reloads;
    doc["budget"] = {
        {"memory", impl.budget.memory},
        {"interrupts", impl.budget.interrupts},
        {"commands", impl.budget.commands},
        {"log", impl.budget.log},
        {"maxStack", impl.budget.maxStack}
    };
    doc["modules"] = Json::array();
    doc["components"] = Json::array();
    doc["systems"] = Json::array();
    doc["generators"] = Json::array();
    if (impl.active) {
        for (const auto& s : impl.active->sources) doc["modules"].push_back(s.path);
        for (const auto& c : impl.active->components) {
            Json fields = Json::array();
            for (const auto& f : c.fields) {
                fields.push_back({{"name", f.name}, {"kind", kindName(f.kind)}, {"column", tsColumnType(f.kind)}});
            }
            doc["components"].push_back({{"name", c.name}, {"module", c.module}, {"fields", std::move(fields)}});
        }
        for (const auto& s : impl.active->systems) {
            doc["systems"].push_back({
                {"name", s.desc.name}, {"module", s.desc.module},
                {"phase", world::phaseName(s.desc.phase)},
                {"reads", s.desc.reads}, {"writes", s.desc.writes},
                {"after", s.desc.after}, {"before", s.desc.before}
            });
        }
        if (impl.active->contentGraph) {
            for (const auto& [key, p] : impl.active->contentGraph->products()) {
                if (p.internal) continue;
                doc["generators"].push_back({
                    {"key", key}, {"id", p.id.text()}, {"kind", p.kind()},
                    {"lifetime", content::lifetimeName(p.lifetime)},
                    {"recipe", base::hex(p.recipe)}, {"digest", base::hex(p.fingerprint)},
                    {"memberPath", p.memberPath}
                });
            }
        }
    }
    Json ops = Json::object();
    for (const auto& [name, op] : impl.registry.operators()) {
        ops[name] = {{"version", op.version}, {"inputs", op.inputs}, {"output", op.outputKind}, {"owner", op.owner}};
    }
    doc["operators"] = std::move(ops);
    Json nativeFns = Json::array();
    for (const auto& fn : impl.services.nativeFunctions) {
        nativeFns.push_back({{"name", fn.name}, {"signature", fn.dtsSig}});
    }
    doc["nativeFunctions"] = std::move(nativeFns);
    return doc.dump();
}

}  // namespace haniya::script
