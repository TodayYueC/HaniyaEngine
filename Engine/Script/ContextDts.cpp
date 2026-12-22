// The hand-written half of @haniya/engine's declarations: built-in components, input, sound,
// window and the StepContext itself. Schema.cpp emits the generated half.
#include "Internal.hpp"
#include <ostream>

namespace haniya::script {

void emitComponentDts(std::ostream& out) {
    out << R"(  export type Vec3Tuple = [number, number, number];
  export type Vec4Tuple = [number, number, number, number];
  export interface TransformData { position?: Vec3Tuple; rotation?: Vec4Tuple; scale?: Vec3Tuple; }
  /** materials[slot] draws the submeshes with that slot; material is shorthand for slot 0. */
  export interface MeshInstanceData { mesh: MeshHandle; material?: MaterialHandle; materials?: readonly MaterialHandle[]; tint?: Vec4Tuple; params?: Vec4Tuple; layers?: number; castShadows?: boolean; pickable?: boolean; }
  export type MeshInstancePatch = Partial<MeshInstanceData>;
  export interface CanvasData { layer?: number; order?: number; scissor?: Vec4Tuple | null; }
  export type LightKind = "directional" | "point" | "spot";
  export interface LightData { kind?: LightKind; color?: Vec3Tuple; intensity?: number; range?: number; inner?: number; outer?: number; castShadows?: boolean; }
  export interface LensData { orthographic?: boolean; fovY?: number; height?: number; near?: number; far?: number; order?: number; layers?: number; viewport?: Vec4Tuple; }
  export type TransformState = Required<TransformData>;
  export interface MeshInstanceState { mesh: MeshHandle; materials: MaterialHandle[]; tint: Vec4Tuple; params: Vec4Tuple; layers: number; castShadows: boolean; pickable: boolean; }
  export type CanvasState = Required<CanvasData>;
  export type LightState = Required<LightData>;
  export type LensState = Required<LensData>;
  export type ComponentState<S extends ComponentSchema> = { [K in keyof S]: S[K] extends FieldToken<string, infer V, unknown> ? V : never };
  export const Transform: TransformRef;
  export const MeshInstance: MeshInstanceRef;
  export const Canvas: CanvasRef;
  export const Light: LightRef;
  export const Lens: LensRef;

  /** Query columns hold one entry (or 3 or 4 numbers) per entity; handles are packed as in ctx.get. */
  export interface CoreColumns {
    "core.Transform": { readonly position: Float32Array; readonly rotation: Float32Array; readonly scale: Float32Array };
    "core.MeshInstance": { readonly mesh: BigUint64Array; readonly material: BigUint64Array; readonly tint: Float32Array; readonly params: Float32Array; readonly layers: Uint32Array; readonly castShadows: Uint8Array; readonly pickable: Uint8Array };
    "core.Canvas": { readonly layer: Int32Array; readonly order: Int32Array; readonly clip: Uint8Array; readonly scissor: Float32Array };
    "core.Light": { readonly kind: LightKind[]; readonly color: Float32Array; readonly intensity: Float32Array; readonly range: Float32Array; readonly inner: Float32Array; readonly outer: Float32Array; readonly castShadows: Uint8Array };
    "core.Lens": { readonly orthographic: Uint8Array; readonly fovY: Float32Array; readonly height: Float32Array; readonly near: Float32Array; readonly far: Float32Array; readonly order: Int32Array; readonly layers: Uint32Array; readonly viewport: Float32Array };
  }
  export type TransformColumns = CoreColumns["core.Transform"];
  type QueryEntry<R> = R extends CoreComponentRef<infer N, infer Tag>
    ? (N extends keyof CoreColumns ? { readonly [K in Tag]: CoreColumns[N] } & { readonly [K in N]: CoreColumns[N] } : never)
    : R extends ComponentRef<infer N, infer S>
      ? (ShortName<N> extends N
          ? { readonly [K in N]: ComponentColumns<S> }
          : { readonly [K in ShortName<N>]: ComponentColumns<S> } & { readonly [K in N]: ComponentColumns<S> })
      : never;
  export type QueryBatch<T extends readonly QueryableRef[]> =
    { readonly count: number; readonly entities: BigUint64Array } & UnionToIntersection<QueryEntry<T[number]>>;

)";
}

void emitContextDts(std::ostream& out) {
    out << R"(  export type GamepadAxis = "leftX" | "leftY" | "rightX" | "rightY" | "leftTrigger" | "rightTrigger";
  export type GamepadButton = "south" | "east" | "west" | "north" | "back" | "guide" | "start" | "leftStick" | "rightStick" | "leftShoulder" | "rightShoulder" | "up" | "down" | "left" | "right" | "misc1" | "rightPaddle1" | "leftPaddle1" | "rightPaddle2" | "leftPaddle2" | "touchpad" | "misc2" | "misc3" | "misc4" | "misc5" | "misc6";
  /** A connected controller. index stays the same while it is connected and is reused after it leaves. */
  export interface Gamepad {
    readonly index: number; readonly name: string;
    /** Sticks -1..1 with +y pointing down, triggers 0..1, without a dead zone. */
    axis(axis: GamepadAxis): number;
    /** A stick as [x, y] with a radial dead zone (default 0.15) removed and the rest rescaled to 0..1. */
    stick(side: "left" | "right", deadZone?: number): [number, number];
    down(button: GamepadButton): boolean; pressed(button: GamepadButton): boolean; released(button: GamepadButton): boolean;
  }
  /** One finger, in the same pixels as mouseX and mouseY. An ended touch is reported for one step. */
  export interface TouchPoint { readonly id: number; readonly x: number; readonly y: number; readonly dx: number; readonly dy: number; readonly pressure: number; readonly phase: "began" | "moved" | "held" | "ended"; }
  export interface InputView {
    readonly width: number; readonly height: number;
    readonly logicalWidth: number; readonly logicalHeight: number;
    readonly dpiScale: number; readonly focused: boolean;
    readonly mouseX: number; readonly mouseY: number;
    readonly mouseDx: number; readonly mouseDy: number;
    readonly wheelX: number; readonly wheelY: number; readonly text: string;
    /** What the window is really doing, which can lag behind or differ from setWindow. */
    readonly mouseLocked: boolean; readonly fullscreen: boolean;
    readonly gamepads: readonly Gamepad[]; readonly touches: readonly TouchPoint[];
    keyDown(scancode: number): boolean; keyPressed(scancode: number): boolean; keyReleased(scancode: number): boolean;
    mouseDown(button: number): boolean; mousePressed(button: number): boolean; mouseReleased(button: number): boolean;
  }
  export type CursorStyle = "default" | "pointer" | "text" | "crosshair" | "move" | "wait" | "progress" | "notAllowed" | "resizeX" | "resizeY" | "resizeNwse" | "resizeNesw" | "hidden";
  export interface WindowOptions {
    /** Hides the cursor and reports unbounded mouseDx and mouseDy. Released while the window has no focus. */
    mouseLocked?: boolean; cursor?: CursorStyle;
    fullscreen?: boolean; vsync?: boolean;
    /** Frames per second to stay under, 0 for no limit. Independent of the simulation rate. */
    maxFps?: number;
    title?: string; width?: number; height?: number;
  }
  /** Motor strengths 0..1. A new rumble replaces the one playing; seconds 0 stops it. */
  export interface RumbleOptions { low?: number; high?: number; leftTrigger?: number; rightTrigger?: number; seconds: number; }

  export type SoundHandle = bigint & { readonly [ResourceBrand]: "Sound" };
  export interface SoundOptions {
    /** 1 is the recorded level; above 1 amplifies. The master bus limits peaks instead of clipping them. */
    gain?: number; pan?: number;
    /** Playback speed and pitch together: 2 is an octave up. */
    rate?: number;
    loop?: boolean; bus?: string;
    /** When every voice is busy the lowest priority gives way first, then the quietest. Default 0. */
    priority?: number;
    fadeIn?: number; startAt?: number;
  }
  export interface SoundChange { gain?: number; pan?: number; rate?: number; loop?: boolean; /** Seconds over which gain, pan and rate move to the new values. */ fade?: number; }
  export interface BusOptions { gain?: number; paused?: boolean; fade?: number; }
  export interface TextStyle { size?: number; /** A name from "fonts" in project.haniya or the key of an asset.font; the default font otherwise. */ font?: string; align?: "left" | "center" | "right"; lineHeight?: number; maxWidth?: number; }
  export interface TextMetrics { width: number; height: number; lines: number; missing: number; }
  export interface LabelDesc extends TextStyle { text: string; color?: Vec4Tuple; layers?: number; pickable?: boolean; }
  export interface ModelInfo {
    /** Parents come first; parent is an index into nodes or -1. matrix is column-major and relative to the parent; meshes are indices into meshes. */
    readonly nodes: readonly { readonly key: string; readonly name: string; readonly parent: number; readonly matrix: number[]; readonly meshes: number[] }[];
    readonly meshes: readonly { readonly key: string; readonly name: string; readonly mesh: MeshHandle; readonly materials: MaterialHandle[] }[];
    readonly materials: readonly { readonly key: string; readonly name: string; readonly material: MaterialHandle }[];
    readonly textures: readonly TextureHandle[];
    readonly bounds: { readonly min: Vec3Tuple; readonly max: Vec3Tuple };
  }
  export interface SpawnModelOptions extends TransformData { parent?: EntityId; /** First part of every entity's origin member; the asset key by default. */ member?: string; layers?: number; castShadows?: boolean; pickable?: boolean; }
  /** nodes matches ModelInfo.nodes; named finds the first node with a name. Destroy root to remove all of it. */
  export interface SpawnedModel { readonly root: EntityId; readonly nodes: readonly EntityId[]; readonly named: Readonly<Record<string, EntityId>>; }
  /** releasing counts resources given up but still drawn with. */
  export interface ResourceStats { readonly meshes: number; readonly textures: number; readonly materials: number; readonly buffers: number; readonly releasing: number; readonly bytes: number; readonly limitBytes: number; }
)";
}

void emitStepContextDts(std::ostream& out) {
    out << R"(  export interface StepContext {
    readonly tick: bigint; readonly dt: number; readonly input: InputView;
    /** The columns are copies. What fn changed in them is stored when it returns, number by number (a rotation as
        one), over whatever set or a nested query stored meanwhile; unchanged values are left alone. One invalid
        value keeps all of it out. */
    query<const T extends readonly [QueryableRef, ...QueryableRef[]]>(components: T, fn: (batch: QueryBatch<T>) => void): void;
    spawn(opts?: { member?: string | string[] }): EntityId;
    destroy(entity: EntityId): void;
    add(entity: EntityId, component: TransformRef, data?: TransformData): void;
    add(entity: EntityId, component: MeshInstanceRef, data: MeshInstanceData): void;
    add(entity: EntityId, component: CanvasRef, data?: CanvasData): void;
    add(entity: EntityId, component: LightRef, data?: LightData): void;
    add(entity: EntityId, component: LensRef, data?: LensData): void;
    add<N extends string, S extends ComponentSchema>(entity: EntityId, component: ComponentRef<N, S>, data?: ComponentInit<S>): void;
    /** Changes only the given fields, at once: get and later systems of this step see it. Needs a committed entity,
        not one spawned in this step. For Transform see also setTransform. */
    set(entity: EntityId, component: TransformRef, data: TransformData): void;
    set(entity: EntityId, component: MeshInstanceRef, data: MeshInstancePatch): void;
    set(entity: EntityId, component: CanvasRef, data: CanvasData): void;
    set(entity: EntityId, component: LightRef, data: LightData): void;
    set(entity: EntityId, component: LensRef, data: LensData): void;
    set<N extends string, S extends ComponentSchema>(entity: EntityId, component: ComponentRef<N, S>, data: ComponentInit<S>): void;
    /** A copy of the component, or undefined when the entity does not have it. */
    get(entity: EntityId, component: TransformRef): TransformState | undefined;
    get(entity: EntityId, component: MeshInstanceRef): MeshInstanceState | undefined;
    get(entity: EntityId, component: CanvasRef): CanvasState | undefined;
    get(entity: EntityId, component: LightRef): LightState | undefined;
    get(entity: EntityId, component: LensRef): LensState | undefined;
    get<N extends string, S extends ComponentSchema>(entity: EntityId, component: ComponentRef<N, S>): ComponentState<S> | undefined;
    has(entity: EntityId, component: AnyComponentRef): boolean;
    remove(entity: EntityId, component: AnyComponentRef): void;
    /** Replaces the whole transform at the end of the step (before Publish systems), over every set or query of this
        step; fields left out get their defaults. Until then get returns the old one. Also works for an entity
        spawned in this step. */
    setTransform(entity: EntityId, transform: TransformData): void;
    setParent(child: EntityId, parent: EntityId | null): void;
    parent(entity: EntityId): EntityId | null;
    children(entity: EntityId): EntityId[];
    alive(entity: EntityId): boolean;
    random(stream?: string): number;
    action(name: string): number; actionPressed(name: string): boolean;
    metric(name: string, value: number): void;
    measureText(text: string, style?: TextStyle): TextMetrics;
    setLabel(entity: EntityId, desc: LabelDesc): void;
    /** Starts with this step's commit. The handle stays harmless after the sound has ended. */
    playSound(sound: string | SoundAsset, opts?: SoundOptions): SoundHandle;
    stopSound(sound: SoundHandle, opts?: { fadeOut?: number }): void;
    pauseSound(sound: SoundHandle): void;
    resumeSound(sound: SoundHandle): void;
    setSound(sound: SoundHandle, change: SoundChange): void;
    /** Every sound plays through one bus and then through "master". A bus exists once it is named. */
    setBus(bus: string, opts: BusOptions): void;
    setWindow(opts: WindowOptions): void;
    rumble(gamepad: number, opts: RumbleOptions): void;
    createMesh(desc: MeshDesc): MeshHandle;
    updateMesh(handle: MeshHandle, patch: MeshUpdateDesc): void;
    createTexture(desc: TextureDesc): TextureHandle;
    /**
     * Draws a texture with a shader, once, when the step ends. The result is an ordinary texture with mip maps:
     * use it for patterns that do not change, and passes or materials for those that do. Development only for now:
     * packed players cannot compile shaders before M3-D.
     */
    renderTexture(desc: RenderTextureDesc): TextureHandle;
    replaceTexture(handle: TextureHandle, desc: TextureDesc): void;
    createBuffer(desc: BufferDesc): BufferHandle;
    updateBuffer(handle: BufferHandle, byteOffset: number, data: ArrayBufferView): void;
    createMaterial(desc: MaterialDesc): MaterialHandle;
    replaceMaterial(handle: MaterialHandle, desc: MaterialDesc): void;
    /** Gives a resource up. Entities, materials and passes that still use it keep drawing; memory is freed after the last use. */
    releaseMesh(handle: MeshHandle): void;
    releaseTexture(handle: TextureHandle): void;
    releaseMaterial(handle: MaterialHandle): void;
    releaseBuffer(handle: BufferHandle): void;
    resourceStats(): ResourceStats;
    compileShader(desc: ShaderDesc): void;
    setAtmosphere(desc: AtmosphereDesc | null): void;
    setRenderPipeline(desc: RenderPipelineDesc | null): void;
    /** The first mesh, material or texture of an asset, by key or by what gen.*, asset.* or defineAsset returned; 0n when it has none. */
    mesh(asset: string | ContentNode): MeshHandle; material(asset: string | ContentNode): MaterialHandle; texture(asset: string | ContentNode): TextureHandle;
    /** Everything a model asset holds. */
    model(asset: string | ContentNode): ModelInfo;
    /** Makes a model's hierarchy: a root placed by the options, and below it one entity per node. */
    spawnModel(asset: string | ContentNode, opts?: SpawnModelOptions): SpawnedModel;
  }
)";
}

}  // namespace haniya::script
