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
  export interface LightData { kind?: LightKind; color?: Vec3Tuple; intensity?: number; range?: number; inner?: number; outer?: number; castShadows?: boolean;
    /** Of a point or spot light: fades with the square of the distance, as in nature, and intensity is what arrives one meter away. Otherwise the light is full at the lamp and fades evenly up to range. */ natural?: boolean;
    /** Bits: it lights the instances whose layers share one, and only those cast its shadow. All by default. */ layers?: number;
    /** How large the lamp is: its shadows get softer with the distance from what casts them. Of a point or spot light in meters, of a directional
        one half the angle in radians that it takes up in the sky (0.0047 for the sun, more for a hazy day). 0, the default, keeps shadows sharp.
        What is closer to a lamp than its radius, such as its own glass, casts no shadow. */ radius?: number; }
  export interface LensData { orthographic?: boolean; fovY?: number; height?: number; near?: number; far?: number; order?: number; layers?: number; viewport?: Vec4Tuple;
    /** Instead of fovY, height and the shape of the window: a matrix from view to clip space as Mat4.perspective makes it, column by column, x to the right, y up and depth from 0 to 1.
        near and far still say which distances it covers. */ projection?: readonly number[] | null; }
  /** The pose an entity is in. Meshes with a skin or shapes follow the pose of the closest entity above them that has one, themselves included; a
      skin then stands where that entity does. joints has 12 numbers for each joint of the model: where its axes x, y and z point and where it is,
      as the entity with the pose sees them. morphs says how much of each shape is there. The package animation-gltf writes poses for you. */
  export interface PoseData { joints?: Float32Array | readonly number[]; morphs?: Float32Array | readonly number[]; }
  /** On what hangs on a skeleton, such as the entities of a model's nodes: which joint of the pose above it moves with. Whoever writes the pose moves it. */
  export interface BoneData { joint: number; }
  export interface PoseState { joints: Float32Array; morphs: Float32Array; }
  export type BoneState = Required<BoneData>;
  export type TransformState = Required<TransformData>;
  export interface MeshInstanceState { mesh: MeshHandle; materials: MaterialHandle[]; tint: Vec4Tuple; params: Vec4Tuple; layers: number; castShadows: boolean; pickable: boolean; }
  export type CanvasState = Required<CanvasData>;
  export type LightState = Required<LightData>;
  export type LensState = Required<LensData>;
  export type ComponentState<S extends ComponentSchema> = { -readonly [K in keyof S]: S[K] extends FieldToken<string, infer V, unknown> ? V : never };
  export const Transform: TransformRef;
  export const MeshInstance: MeshInstanceRef;
  export const Canvas: CanvasRef;
  export const Light: LightRef;
  export const Lens: LensRef;
  export const Pose: PoseRef;
  export const Bone: BoneRef;

  /** Query columns hold one entry (or 3 or 4 numbers) per entity; handles are packed as in ctx.get. */
  export interface CoreColumns {
    "core.Transform": { readonly position: Float32Array; readonly rotation: Float32Array; readonly scale: Float32Array };
    "core.MeshInstance": { readonly mesh: BigUint64Array; readonly material: BigUint64Array; readonly tint: Float32Array; readonly params: Float32Array; readonly layers: Uint32Array; readonly castShadows: Uint8Array; readonly pickable: Uint8Array };
    "core.Canvas": { readonly layer: Int32Array; readonly order: Int32Array; readonly clip: Uint8Array; readonly scissor: Float32Array };
    "core.Light": { readonly kind: LightKind[]; readonly color: Float32Array; readonly intensity: Float32Array; readonly range: Float32Array; readonly inner: Float32Array; readonly outer: Float32Array; readonly castShadows: Uint8Array; readonly natural: Uint8Array; readonly layers: Uint32Array; readonly radius: Float32Array };
    "core.Lens": { readonly orthographic: Uint8Array; readonly fovY: Float32Array; readonly height: Float32Array; readonly near: Float32Array; readonly far: Float32Array; readonly order: Int32Array; readonly layers: Uint32Array; readonly viewport: Float32Array };
    "core.Pose": {};
    "core.Bone": { readonly joint: Int32Array };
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
    out << R"(  /** A connected controller. index stays the same while it is connected and is reused after it leaves. */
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
    /** True in the last step of the game, because its window was closed or its server told to stop. What ctx.files is asked to write now is still written. */
    readonly closing: boolean;
    /** server: the game runs with --server, without window, sound and GPU. arguments: what follows "--" on the command line. */
    readonly launch: { readonly server: boolean; readonly arguments: readonly string[] };
    /** Null when passes with this native name run here, otherwise why not, such as a feature the graphics card lacks. */
    nativeProblem(name: string): string | null;
    readonly mouseX: number; readonly mouseY: number;
    readonly mouseDx: number; readonly mouseDy: number;
    readonly wheelX: number; readonly wheelY: number;
    /** What was typed in this step, while setTextInput is on. Keys keep reporting as well. */
    readonly text: string; readonly textInput: boolean;
    /** Text an input method is still composing; draw it at the text cursor. cursor and length count characters and mark the selected part. */
    readonly composition: { readonly text: string; readonly cursor: number; readonly length: number } | null;
    /** The answer to requestClipboard, for one step; null otherwise. */
    readonly clipboard: string | null;
    /** The key, button or axis that was just used, in the form rebind takes, for "press a key" screens; null otherwise. */
    readonly lastInput: ActionBinding | null;
    /** Why the controls chosen with rebind could not be stored, from the next step on. They work, but are lost when the game ends. null when they are stored. */
    readonly bindingsError: string | null;
    /** The language the user set in the system, such as "zh-CN" or "en-US"; empty when it is not known. */
    readonly language: string;
    /** Position and size in window units on the desktop; the first is the main display and current has the window. */
    readonly displays: readonly { readonly name: string; readonly x: number; readonly y: number; readonly width: number; readonly height: number; readonly refreshRate: number; readonly scale: number; readonly current: boolean }[];
    /** What the window is really doing, which can lag behind or differ from setWindow. */
    readonly mouseLocked: boolean; readonly fullscreen: boolean;
    readonly gamepads: readonly Gamepad[]; readonly touches: readonly TouchPoint[];
    /** The sample counts RenderSettings.antialias.msaa accepts on this GPU, 1 (off) included. */
    readonly msaa: readonly number[];
    keyDown(key: KeyName | number): boolean; keyPressed(key: KeyName | number): boolean; keyReleased(key: KeyName | number): boolean;
    /** A name, or its number from 1: left, middle, right, x1, x2. */
    mouseDown(button: MouseButton): boolean; mousePressed(button: MouseButton): boolean; mouseReleased(button: MouseButton): boolean;
  }
  export type MouseButton = "left" | "middle" | "right" | "x1" | "x2" | 1 | 2 | 3 | 4 | 5;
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
  /** Numbers between -1 and 1, rate (48000) of them each second. With 2 channels left and right take turns. */
  export interface SoundSamples { samples: Float32Array; rate?: number; channels?: 1 | 2; }
  export interface MadeSound { readonly seconds: number; /** Gives its memory back; what is playing goes on to its end. */ release(): void; }
  /**
   * Plays what write adds, in order, once ctx.playSound(stream) has started it. Keep a little ahead, or there are gaps:
   *   while (stream.queued < 0.1) stream.write(next(960));
   */
  export interface SoundStream {
    /** Seconds that are written and not yet played. */
    readonly queued: number;
    write(samples: Float32Array): void;
    /** Nothing follows: the sound ends when all is played. */
    end(): void;
    /** Ends it now and gives its memory back. */
    release(): void;
  }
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
  export interface TextStyle { size?: number; /** A name from "fonts" in project.haniya or the key of an asset.font; the default font otherwise. */ font?: string; /** Which part of the lines is at x = 0. start and end are left and right, and the other way round for text that is read from the right. */ align?: TextAlign; lineHeight?: number; maxWidth?: number;
    /** What of the text stands on y = 0: the line the first letters stand on (alphabetic, the default), or the top, the middle or the bottom of all lines. */ baseline?: "alphabetic" | "top" | "middle" | "bottom";
    /** Where paragraphs begin: "auto", the default, goes by the first letter. */ direction?: "auto" | "ltr" | "rtl";
    /** Lets words that are wider than maxWidth go on in the next line. */ breakWords?: boolean;
    /** Such as "ja" or "zh-Hans": picks between forms of a letter, and where lines may break. */ language?: string;
    /** Added between characters, in the unit of size. */ letterSpacing?: number;
    /** Of OpenType, such as "tnum, -liga". */ features?: string;
    /** Around the letters of a label, up to about a seventh of the size wide. Black by default. */ outline?: TextOutline | null;
    /** Behind the letters of a label; blur is how soft it is, up to a seventh of the size. */ shadow?: TextShadow | null; }
  export interface TextOutline { width: number; color?: Vec4Tuple; }
  export interface TextShadow { x?: number; /** Up; below the letters it is negative. */ y?: number; blur?: number; color?: Vec4Tuple; }
  export type TextAlign = "left" | "center" | "right" | "start" | "end";
  /** A part of a text that looks different. With a width it is room for something else, such as an icon; layoutText says where. Sizes are in the unit of TextStyle.size. */
  export interface TextSpan { text?: string; font?: string; size?: number; /** Linear, as for labels. */ color?: Vec4Tuple; /** Of its baseline. */ rise?: number; letterSpacing?: number; features?: string; /** null for none, where the text has one. */ outline?: TextOutline | null; shadow?: TextShadow | null;
    width?: number; /** Above the baseline. */ height?: number; /** Below it. */ depth?: number; }
  export type TextContent = string | readonly (string | TextSpan)[];
  /** Where all is, with y up as in labels. Characters are counted like those of a string, over all spans; room for something else counts as one. */
  export interface TextLayout {
    readonly width: number; readonly height: number; readonly left: number; readonly right: number; readonly top: number; readonly bottom: number; readonly missing: number;
    /** `to` is behind the last character of the line, spaces included and a newline not. */
    readonly lines: readonly { readonly from: number; readonly to: number; readonly left: number; readonly right: number; readonly baseline: number; readonly top: number; readonly bottom: number; readonly rtl: boolean }[];
    /** What a reader sees as one letter, which may be several characters, in the order of the text. */
    readonly letters: readonly { readonly at: number; readonly line: number; readonly left: number; readonly right: number; readonly rtl: boolean }[];
    /** Of spans with a width. */
    readonly objects: readonly { readonly span: number; readonly left: number; readonly right: number; readonly top: number; readonly bottom: number }[];
  }
  export interface TextMetrics { width: number; height: number; lines: number; missing: number; }
  export interface LabelDesc extends TextStyle { text: TextContent; /** Of parts without their own. Its alpha counts for all, and the pictures of emoji keep their colours. */ color?: Vec4Tuple; layers?: number; pickable?: boolean; }
  /** Pixels of the texture, and of an animated file its frames. With columns they are in rows from the top left of one picture, without they are its layers. */
  export interface ImageInfo {
    readonly width: number; readonly height: number; readonly layers: number; /** As in createTexture, or a compressed one such as "bc7". */ readonly format: string; readonly alpha: boolean;
    readonly frames?: { /** How long each shows. */ readonly seconds: readonly number[]; readonly columns?: number; readonly width: number; readonly height: number };
  }
  export interface ModelInfo {
    /** Parents come first; parent is an index into nodes or -1. matrix is column-major and relative to the parent; meshes are indices into meshes. */
    readonly nodes: readonly { readonly key: string; readonly name: string; readonly parent: number; readonly matrix: number[]; readonly meshes: number[] }[];
    readonly meshes: readonly { readonly key: string; readonly name: string; readonly mesh: MeshHandle; readonly materials: MaterialHandle[] }[];
    readonly materials: readonly { readonly key: string; readonly name: string; readonly material: MaterialHandle }[];
    readonly textures: readonly TextureHandle[];
    readonly bounds: { readonly min: Vec3Tuple; readonly max: Vec3Tuple };
    /** Its skeleton at rest: each joint relative to its parent, which comes before it, or -1. Joints that nothing hangs on have no node and no entity. */
    readonly joints: readonly { readonly name: string; readonly parent: number; readonly position: Vec3Tuple; readonly rotation: Vec4Tuple; readonly scale: Vec3Tuple }[];
    /** Other shapes of its meshes, in the order of PoseData.morphs. */ readonly morphs: readonly { readonly name: string; readonly rest: number }[];
    readonly clips: readonly { readonly name: string; readonly seconds: number }[];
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
    /** The id is final: keep it in variables or components and use it in later steps. The entity itself appears at
        the end of this step; until then only commands (add, setTransform, setParent, setLabel, destroy...) can name it. */
    spawn(opts?: { member?: string | string[] }): EntityId;
    destroy(entity: EntityId): void;
    add(entity: EntityId, component: TransformRef, data?: TransformData): void;
    add(entity: EntityId, component: MeshInstanceRef, data: MeshInstanceData): void;
    add(entity: EntityId, component: CanvasRef, data?: CanvasData): void;
    add(entity: EntityId, component: LightRef, data?: LightData): void;
    add(entity: EntityId, component: LensRef, data?: LensData): void;
    add(entity: EntityId, component: PoseRef, data?: PoseData): void;
    add(entity: EntityId, component: BoneRef, data: BoneData): void;
    add<N extends string, S extends ComponentSchema>(entity: EntityId, component: ComponentRef<N, S>, data?: ComponentInit<S>): void;
    /** Changes only the given fields, at once: get and later systems of this step see it. Not for
        an entity spawned in this step. For Transform see also setTransform. */
    set(entity: EntityId, component: TransformRef, data: TransformData): void;
    set(entity: EntityId, component: MeshInstanceRef, data: MeshInstancePatch): void;
    set(entity: EntityId, component: CanvasRef, data: CanvasData): void;
    set(entity: EntityId, component: LightRef, data: LightData): void;
    set(entity: EntityId, component: LensRef, data: LensData): void;
    set(entity: EntityId, component: PoseRef, data: PoseData): void;
    set(entity: EntityId, component: BoneRef, data: BoneData): void;
    set<N extends string, S extends ComponentSchema>(entity: EntityId, component: ComponentRef<N, S>, data: ComponentInit<S>): void;
    /** A copy of the component, or undefined when the entity does not have it. */
    get(entity: EntityId, component: TransformRef): TransformState | undefined;
    get(entity: EntityId, component: MeshInstanceRef): MeshInstanceState | undefined;
    get(entity: EntityId, component: CanvasRef): CanvasState | undefined;
    get(entity: EntityId, component: LightRef): LightState | undefined;
    get(entity: EntityId, component: LensRef): LensState | undefined;
    get(entity: EntityId, component: PoseRef): PoseState | undefined;
    get(entity: EntityId, component: BoneRef): BoneState | undefined;
    get<N extends string, S extends ComponentSchema>(entity: EntityId, component: ComponentRef<N, S>): ComponentState<S> | undefined;
    /** Sends an event; systems that read it get it in the next step. Fields left out have their defaults. */
    emit<N extends string, S extends ComponentSchema>(event: EventRef<N, S>, data?: ComponentInit<S>): void;
    /** What was emitted during the previous step, in the order it was emitted: systems run in the same order every time. */
    events<N extends string, S extends ComponentSchema>(event: EventRef<N, S>): readonly ComponentState<S>[];
    /** As the step found the world: false for what was spawned or added in this very step, which is there from its end on. */
    has(entity: EntityId, component: AnyComponentRef): boolean;
    remove(entity: EntityId, component: AnyComponentRef): void;
    /** Replaces the whole transform at the end of the step (before Publish systems), over every set or query of this
        step; fields left out get their defaults. Until then get returns the old one. Also works for an entity
        spawned in this step. */
    setTransform(entity: EntityId, transform: TransformData): void;
    setParent(child: EntityId, parent: EntityId | null): void;
    parent(entity: EntityId): EntityId | null;
    /** Where it is in the world, with all of its parents, for Mat4.decompose or Mat4.transformPoint; needs Transform in reads. */
    worldMatrix(entity: EntityId): Mat4;
    children(entity: EntityId): EntityId[];
    /**
     * The nearest triangle of a mesh in the game that the ray meets, or null. The answer is exact and the same on every computer, also on a
     * server; it does not know what a vertex shader moves (see pick) and leaves out what is on the canvas. Changes made with set count at
     * once, what this step spawns from the next one on. The system needs MeshInstance and Transform among its reads. Thousands of rays a step
     * are fine; the first one near a mesh sorts its triangles.
     *   const ground = ctx.raycast({ origin: [x, 100, z], direction: [0, -1, 0] }, { layers: 2 });
     */
    raycast(ray: Ray, opts?: RaycastOptions): SceneHit | null;
    /** The nearest hit of every entity on the way, nearest first. */
    raycastAll(ray: Ray, opts?: RaycastOptions): SceneHit[];
    /**
     * What is drawn at a pixel of the window (input.mouseX, input.mouseY), or null. Exactly what is seen, moved by shaders or on the canvas, of
     * the instances with pickable. Like the reads below it is answered with the next picture, a step or a few later, and part of recordings. Graphics
     * cards round differently, so what must be the same for all players of a game is better decided with raycast.
     */
    pick(x: number, y: number): Pending<PickedPoint | null, GpuProblem>;
    /** Pixels of a texture. Those that were loaded or came from the game are there at once, also on a server; what shaders drew follows. */
    readTexture(texture: TextureHandle, region?: ReadRegion): Pending<ReadPixels, GpuProblem>;
    /** Pixels of a target of the render pipeline, as the next picture leaves it; or "picture", all that is seen (a thumbnail for a save), "sceneColor",
        linear and before the effects, or "sceneDepth", from 0 near to 1 far. */
    readTarget(target: string, region?: ReadRegion): Pending<ReadPixels, GpuProblem>;
    /** What compute shaders wrote into a buffer, after the next picture. */
    readBuffer(buffer: BufferHandle, range?: { offset?: number; bytes?: number }): Pending<ArrayBuffer, GpuProblem>;
    /** False once the entity was destroyed. Everything else done with its id then throws. */
    alive(entity: EntityId): boolean;
    /** From 0 to below 1. Every start of the game has other numbers; haniya v2, haniya test and a player started with
     *  --seed have the same ones again, and a recording repeats its own. That goes for Math.random, too. */
    random(stream?: string): number;
    /** The value of an action from "actions" in project.haniya, 0 at rest; pressed and released are true in the step it leaves or reaches 0. */
    action(name: ActionName): number; actionPressed(name: ActionName): boolean; actionReleased(name: ActionName): boolean;
    /** What drives an action now: the project's bindings, or those the player chose. */
    actionBindings(name: ActionName): ActionBinding[];
    /** Changes the controls of an action from the next step on and keeps them for the next start; null returns to the project's own. */
    rebind(name: ActionName, bindings: readonly ActionBinding[] | null): void;
    metric(name: string, value: number): void;
    readonly files: PlayerFiles;
    readonly tasks: BackgroundTasks;
    readonly assets: AssetLoading;
    readonly scenes: Scenes;
    readonly net: Network;
    /**
     * The chosen components of entities as plain values: of all that have every component of the first list, or of the entities in it.
     * With random also what ctx.random gives next, with packages what the packages in use keep, such as speeds in physics. Reads the components, so the system declares them.
     */
    capture(which: readonly QueryableRef[] | readonly EntityId[], components: readonly QueryableRef[], options?: { random?: boolean; packages?: boolean }): WorldState;
    /**
     * Brings captured entities back when the step ends, and returns them in the order of the state; what the scene has lost since is undefined.
     * replace names components: entities that have them all and are not in the state are destroyed.
     */
    restore(state: WorldState, options?: { replace?: readonly QueryableRef[] }): { entities: (EntityId | undefined)[]; lost: string[] };
    measureText(text: TextContent, style?: TextStyle): TextMetrics;
    /** Lines, letters and room for icons: for carets, selections, links and text that appears letter by letter. */
    layoutText(text: TextContent, style?: TextStyle): TextLayout;
    setLabel(entity: EntityId, desc: LabelDesc): void;
    /** Starts with this step's commit. The handle stays harmless after the sound has ended. A name, an asset, or what the next two return. */
    playSound(sound: string | ContentNode | MadeSound | SoundStream, opts?: SoundOptions): SoundHandle;
    /** A sound made of numbers, for those that are different each time; use gen.sound in defineAsset for those that are not. */
    createSound(desc: SoundSamples): MadeSound;
    /** A sound whose samples follow while it plays: music that the game makes up as it goes, voices, engines. */
    createSoundStream(desc?: { rate?: number; channels?: 1 | 2 }): SoundStream;
    stopSound(sound: SoundHandle, opts?: { fadeOut?: number }): void;
    pauseSound(sound: SoundHandle): void;
    resumeSound(sound: SoundHandle): void;
    setSound(sound: SoundHandle, change: SoundChange): void;
    /** Every sound plays through one bus and then through "master". A bus exists once it is named. */
    setBus(bus: string, opts: BusOptions): void;
    setWindow(opts: WindowOptions): void;
    /** Turns text entry on for a field at this place (window units, like the mouse) or off with null. Input methods show their
        candidates next to it: call it again when the field moves. cursor is the distance from x to where new text goes in. While a
        composition is shown, keep it at the start of that and not at composition.cursor: the candidates stay where they open. */
    setTextInput(field: { x: number; y: number; width: number; height: number; cursor?: number } | null): void;
    setClipboard(text: string): void;
    /** The text arrives in ctx.input.clipboard in the next step. */
    requestClipboard(): void;
    /** Ends the game after this step. */
    quit(): void;
    rumble(gamepad: number, opts: RumbleOptions): void;
    /** levels: make coarser levels of detail now, which are drawn far away. Static content has them by itself; updateMesh drops them. */
    createMesh(desc: MeshDesc & { levels?: boolean }): MeshHandle;
    /** A copy of the triangles of a mesh that exists, whether it came from a file, from the build or from createMesh. An asset has one mesh for all who
        show it, and updateMesh changes it for all; to bend, cut or break a single one, give it its own:
          const { mesh } = ctx.get(wall, MeshInstance)!, own = ctx.readMesh(mesh);  // change own.positions
          ctx.set(wall, MeshInstance, { mesh: ctx.createMesh(own) }); */
    readMesh(handle: MeshHandle): ReadMesh;
    /** The bytes that gen.data or asset.data keeps, or that an operator of a package made: new Float32Array(ctx.readData(table).buffer). */
    readData(asset: string | ContentNode): Uint8Array;
    /** The same as text in UTF-8: JSON.parse(ctx.readText(levels)). */
    readText(asset: string | ContentNode): string;
    updateMesh(handle: MeshHandle, patch: MeshUpdateDesc): void;
    createTexture(desc: TextureDesc): TextureHandle;
    /**
     * Draws a texture with a shader, once, when the step ends. The result is an ordinary texture with mip maps:
     * use it for patterns that do not change, and passes or materials for those that do.
     */
    renderTexture(desc: RenderTextureDesc): TextureHandle;
    replaceTexture(handle: TextureHandle, desc: TextureDesc): void;
    /** New pixels for a part of a texture, rows from the top in its own format: a map that is uncovered, paint on a wall, footprints in snow.
        Only these pixels go to the graphics card, unless the texture has smaller levels: give it mipmaps: false when it changes all the time. */
    updateTexture(handle: TextureHandle, region: { x: number; y: number; width: number; height: number; /** Or slice, or side of a cube. */ layer?: number; pixels: ArrayBufferView }): void;
    createBuffer(desc: BufferDesc): BufferHandle;
    updateBuffer(handle: BufferHandle, byteOffset: number, data: ArrayBufferView): void;
    createMaterial(desc: MaterialDesc): MaterialHandle;
    replaceMaterial(handle: MaterialHandle, desc: MaterialDesc): void;
    /** Values for all shaders at once, such as { snow: 0.5, player: [x, y, z] }: whatever has a uniform of that name and is not given one by its material, pass,
        sky or fog uses it from the end of this step on. They stay until they are set again; null takes one away. */
    setUniforms(values: Record<string, UniformValueInput | null>): void;
    /** Gives a resource up. Entities, materials and passes that still use it keep drawing; memory is freed after the last use. */
    releaseMesh(handle: MeshHandle): void;
    releaseTexture(handle: TextureHandle): void;
    releaseMaterial(handle: MaterialHandle): void;
    releaseBuffer(handle: BufferHandle): void;
    resourceStats(): ResourceStats;
    /** A shader from now on. Releases have those of the game's first second; use defineShader for others that are known beforehand, and
        "build": {"shaderCompiler": true} in project.haniya for those that are written while the game runs. */
    compileShader(desc: ShaderDesc): void;
    setAtmosphere(desc: AtmosphereDesc | null): void;
    /** What the frame is drawn with; null for nothing of your own. Each call replaces what the last one for the same part set: a package or
        a system that adds an effect of its own names it, such as { part: "rain" }, and leaves those of others alone. */
    setRenderPipeline(desc: RenderPipelineDesc | null, options?: { part?: string }): void;
    /** Antialiasing, render scale, shadows and ambient light; null for the defaults. */
    setRenderSettings(settings: RenderSettings | null): void;
    /** Shows this step's movement of an entity and all below it at once instead of evenly between steps, for teleports.
        For a camera it is a cut: nothing of the previous picture is reused. */
    skipInterpolation(entity: EntityId): void;
    /** Lines for looking at positions, sizes and paths while developing. */
    readonly debug: DebugDraw;
    /** Runs the function and returns what it returns. `haniya profile` lists the time under this name, inside its system. */
    measure<T>(name: string, run: () => T): T;
    /** The first mesh, material or texture of an asset, by key or by what gen.*, asset.* or defineAsset returned; 0n when it has none. */
    mesh(asset: string | ContentNode): MeshHandle; material(asset: string | ContentNode): MaterialHandle; texture(asset: string | ContentNode): TextureHandle;
    /** What an image asset is, such as the frames of an animation. */
    image(asset: string | ContentNode): ImageInfo;
    /** Everything a model asset holds. */
    model(asset: string | ContentNode): ModelInfo;
    /** Makes a model's hierarchy: a root placed by the options, and below it one entity per node. A scene works too, as what other engines call a
        prefab: one entity per object with its components, and `named` has them by path, such as "hall/lamp". */
    spawnModel(asset: string | ContentNode, opts?: SpawnModelOptions): SpawnedModel;
    /** An object of the scene file by name or id, or a scene of defineScene; with `member` something in it: "village/house0", or a node of its
        model. Undefined when there is none or it was destroyed. */
    sceneObject(object: string | ContentNode, member?: string): EntityId | undefined;
  }
)";
}

}  // namespace haniya::script
