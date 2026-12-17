#include "Internal.hpp"
#include <nlohmann/json.hpp>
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

void emitOperatorsDts(std::ostringstream& out, const content::Registry& registry) {
    out << "  export const gen: {\n";
    for (const auto& [name, op] : registry.operators()) {
        out << "    " << name << "(...args: (ContentNode | Record<string, unknown>)[]): ContentNode;\n";
        (void)op;
    }
    out << "  };\n";
}

}  // namespace

std::string buildBuiltinDts(const content::Registry& registry) {
    std::ostringstream out;
    out << "// Generated from single-source Engine/Script/Schema.cpp. Do not hand-edit.\n";
    out << "declare module \"@haniya/engine\" {\n";
    out << "  declare const EntityBrand: unique symbol;\n";
    out << "  declare const ResourceBrand: unique symbol;\n";
    out << "  export type EntityId = bigint & { readonly [EntityBrand]: \"EntityId\" };\n";
    out << "  export type Seed64 = bigint;\n";
    out << "  export type MeshHandle = bigint & { readonly [ResourceBrand]: \"Mesh\" };\n";
    out << "  export type TextureHandle = bigint & { readonly [ResourceBrand]: \"Texture\" };\n";
    out << "  export type MaterialHandle = bigint & { readonly [ResourceBrand]: \"Material\" };\n";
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
    out << "  export interface ComponentRef<S extends ComponentSchema = ComponentSchema> {\n";
    out << "    readonly name: string;\n";
    out << "    readonly __schema?: S;\n";
    out << "  }\n";
    out << "  export type ComponentInit<S extends ComponentSchema> = {\n";
    out << "    [K in keyof S]?: S[K] extends FieldToken<string, infer V, unknown> ? V : never;\n";
    out << "  };\n";
    out << "  export type ComponentColumns<S extends ComponentSchema> = {\n";
    out << "    [K in keyof S]: S[K] extends FieldToken<string, unknown, infer C> ? C : never;\n";
    out << "  };\n";
    out << "  export function defineComponent<S extends ComponentSchema>(name: string, schema: S): ComponentRef<S>;\n\n";

    out << "  export interface TransformData { position?: [number, number, number]; rotation?: [number, number, number, number]; scale?: [number, number, number]; }\n";
    out << "  export interface MeshInstanceData { mesh: MeshHandle; material?: MaterialHandle; materials?: MaterialHandle[]; tint?: [number, number, number, number]; layers?: number; castShadows?: boolean; pickable?: boolean; }\n";
    out << "  export interface CanvasData { layer?: number; order?: number; scissor?: [number, number, number, number]; }\n";
    out << "  export interface LightData { kind?: \"directional\" | \"point\" | \"spot\"; color?: [number, number, number]; intensity?: number; range?: number; }\n";
    out << "  export interface LensData { orthographic?: boolean; fovY?: number; height?: number; near?: number; far?: number; order?: number; viewport?: [number, number, number, number]; }\n";
    out << "  export const Transform: ComponentRef<ComponentSchema>;\n";
    out << "  export const MeshInstance: ComponentRef<ComponentSchema>;\n";
    out << "  export const Canvas: ComponentRef<ComponentSchema>;\n";
    out << "  export const Light: ComponentRef<ComponentSchema>;\n";
    out << "  export const Lens: ComponentRef<ComponentSchema>;\n\n";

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
    out << "  export interface LabelDesc extends TextStyle { text: string; color?: [number, number, number, number]; pickable?: boolean; }\n";
    out << "  export interface MeshDesc { name?: string; positions: Float32Array | number[]; indices: Uint32Array | Uint16Array | number[]; normals?: Float32Array | number[]; uvs?: Float32Array | number[]; colors?: Float32Array | number[]; }\n";
    out << "  export interface TextureDesc { name?: string; width: number; height: number; pixels: Uint8Array; format?: \"rgba8\" | \"r8\"; srgb?: boolean; }\n";
    out << "  export interface MaterialDesc { name?: string; baseColor?: [number, number, number, number]; baseTexture?: TextureHandle; metallic?: number; roughness?: number; unlit?: boolean; doubleSided?: boolean; alpha?: \"opaque\" | \"mask\" | \"blend\"; cutoff?: number; shader?: string; }\n";
    out << "  export interface QueryBatch { readonly count: number; readonly entities: BigUint64Array; [component: string]: any; }\n";
    out << "  export interface StepContext {\n";
    out << "    readonly tick: bigint; readonly dt: number; readonly input: InputView;\n";
    out << "    query(components: (ComponentRef | string)[], fn: (batch: QueryBatch) => void): void;\n";
    out << "    spawn(opts?: { member?: string | string[] }): EntityId;\n";
    out << "    destroy(entity: EntityId): void;\n";
    out << "    add<S extends ComponentSchema>(entity: EntityId, component: ComponentRef<S>, data?: ComponentInit<S> | TransformData | MeshInstanceData | CanvasData | LightData | LensData): void;\n";
    out << "    add(entity: EntityId, component: string, data?: Record<string, unknown>): void;\n";
    out << "    remove(entity: EntityId, component: ComponentRef | string): void;\n";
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
    out << "    createTexture(desc: TextureDesc): TextureHandle;\n";
    out << "    createMaterial(desc: MaterialDesc): MaterialHandle;\n";
    out << "    mesh(key: string): MeshHandle; material(key: string): MaterialHandle; texture(key: string): TextureHandle;\n";
    out << "  }\n";
    out << "  export interface SystemDesc {\n";
    out << "    name: string; phase?: Phase;\n";
    out << "    reads?: (ComponentRef | string)[]; writes?: (ComponentRef | string)[];\n";
    out << "    after?: string[]; before?: string[];\n";
    out << "    run(ctx: StepContext): void;\n";
    out << "  }\n";
    out << "  export function defineSystem(desc: SystemDesc): void;\n\n";

    out << "  export interface ContentNode { readonly key: string; readonly op: string; }\n";
    out << "  export interface AssetOptions { lifetime?: Lifetime; seed?: Seed64; member?: string[]; }\n";
    out << "  export interface ContentGroup { readonly path: string[]; add(key: string, node: ContentNode): ContentNode; }\n";
    out << "  export function defineAsset(key: string, nodeOrFn: ContentNode | (() => ContentNode), opts?: AssetOptions): ContentNode;\n";
    out << "  export function group(path?: string | string[]): ContentGroup;\n";
    emitOperatorsDts(out, registry);
    out << "}\n";
    return out.str();
}

std::string buildHostDts(const Host::Impl& impl) {
    std::ostringstream out;
    out << buildBuiltinDts(impl.registry);
    if (impl.active && !impl.active->components.empty()) {
        out << "\n// Active project components\n";
        for (const auto& c : impl.active->components) {
            out << "// Component " << c.name << " {\n";
            for (const auto& f : c.fields)
                out << "//   " << f.name << ": " << tsValueType(f.kind) << " (" << tsColumnType(f.kind) << ");\n";
            out << "// }\n";
        }
    }
    return out.str();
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
    return doc.dump();
}

}  // namespace haniya::script
