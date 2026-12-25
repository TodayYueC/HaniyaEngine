// Declarations of the JavaScript part of @haniya/engine (Lib/).
#include "Internal.hpp"
#include <haniya/render/Names.hpp>
#include <ostream>

namespace haniya::script {

std::string operatorParamsDts(const content::Operator& op) {
    std::string out;
    const auto meta = [&](const std::string& name) {
        const auto it = op.paramMeta.find(name);
        return it == op.paramMeta.end() ? nullptr : &it->second;
    };
    for (const auto& [name, unused] : op.defaults) {
        (void)unused;
        const auto* m = meta(name);
        out += name + (m && m->boolean ? "?: boolean | number; " : "?: number; ");
    }
    for (const auto& [name, unused] : op.stringDefaults) {
        (void)unused;
        std::string type;
        if (const auto* m = meta(name))
            for (const auto& choice : m->choices) type += (type.empty() ? "\"" : " | \"") + choice + "\"";
        out += name + "?: " + (type.empty() ? "string" : type) + "; ";
    }
    for (const auto& [name, unused] : op.arrayDefaults) {
        (void)unused;
        std::string type = "readonly number[]";
        if (const auto blob = op.blobs.find(name); blob != op.blobs.end())
            type += blob->second == content::Element::Float32 ? " | Float32Array" : blob->second == content::Element::Uint32 ? " | Uint32Array | Uint16Array" : " | ArrayBufferView";
        if (name == "submeshes") type += " | readonly SubmeshDesc[]";
        out += name + "?: " + type + "; ";
    }
    if (op.contours || op.optionalContours) out += "rings?: readonly Ring[]; ";
    if (op.blobs.contains("bends")) out += "skin?: MeshSkinDesc; morphs?: readonly MeshMorphDesc[]; ";
    if (op.blobs.contains("rig")) out += "joints?: readonly JointDesc[]; clips?: readonly ClipDesc[]; ";
    return out;
}

void emitAssetDts(std::ostream& out) {
    out << R"(  export interface AssetFileOptions { /** Name for ctx.texture, ctx.playSound and the like; the path by default. */ key?: string; /** Fail instead of leaving out what the engine cannot represent. Losses are listed by describe otherwise. */ strict?: boolean;
    /** Only what gen.* makes of the file comes into the game: the file itself is not in a release, not in memory, and has no key. */ input?: boolean; }
  /**
   * Block compression: a quarter of the memory or less, and faster to draw, for a small loss. "auto" takes bc7 for colours, bc5 for normal
   * maps, bc4 for one channel and bc6h for HDR without transparency; bc1 is half the size of bc7 and rougher. Pixel art and masks that must be exact stay "none".
   */
  export type TextureCompression = "none" | "auto" | "bc7" | "bc1" | "bc3" | "bc4" | "bc5" | "bc6h";
  export interface TextureFileOptions extends AssetFileOptions { /** "normal" and "data" keep the values as they are; "color" is sRGB. */ usage?: "color" | "data" | "normal"; wrap?: WrapMode; filter?: FilterMode; mipmaps?: boolean; compress?: TextureCompression;
    /** An animated GIF or WebP: its first frame, all frames in rows from the top left, or a texture array. ctx.image tells where they are and how long each shows. */
    frames?: "first" | "sheet" | "array";
    /** Pixels along the longer side of an SVG drawing; the size it asks for by default. */ size?: number;
    /** Which picture of an OpenEXR file with several layers or parts; the first by default. */ layer?: string; }
  export interface ModelFileOptions extends AssetFileOptions { /** For all its images. */ compress?: TextureCompression; scale?: number; /** Puts the middle, or the middle of the underside, at 0, 0, 0. */ origin?: "source" | "center" | "bottom";
    /** Brings the lights and cameras of the file along as Light and Lens of the spawned entities; left out by default. */ lights?: boolean; cameras?: boolean;
    /** Times the intensity of its lights: programs disagree about their unit. A glTF that Blender wrote with its usual settings needs 1 / 683. */ lightScale?: number;
    /** "skip" leaves out pictures that the file or its .mtl names but that are not in the project, and lists them in the losses; by default they are an error. */ missing?: "error" | "skip"; }
  export interface SoundFileOptions extends AssetFileOptions { /** Which sound of an Ogg file with several that play at the same time, counted from 0. */ track?: number; }
  export interface FontFileOptions extends AssetFileOptions { /** Which font of a .ttc or .otc collection. */ face?: number; }
  export type TextureAsset = ContentNode & { readonly op: "asset.texture" };
  export type ModelAsset = ContentNode & { readonly op: "asset.model" };
  export type SoundAsset = ContentNode & { readonly op: "asset.sound" };
  export type FontAsset = ContentNode & { readonly op: "asset.font" };
  export type DataAsset = ContentNode & { readonly op: "asset.data" };
  /**
   * Project files, loaded with the modules and packed with the game wherever they are. The extension may be left out:
   * "Art/wall" is Art/wall.png today and Art/wall.jpg tomorrow, without a change of code. A file whose content is not
   * what its extension says is an error that names the real format.
   */
  export const asset: {
    /** PNG, JPEG, WebP, BMP, TGA, GIF, SVG, PSD, Radiance HDR, OpenEXR, DDS, KTX or KTX2. Use it with ctx.texture. 16-bit and HDR files keep their precision. */
    texture(path: string, opts?: TextureFileOptions): TextureAsset;
    /** glTF, GLB, FBX, COLLADA (.dae) or OBJ. Everything arrives in meters with +Y up, whatever the file says. Use it with ctx.spawnModel or ctx.model. */
    model(path: string, opts?: ModelFileOptions): ModelAsset;
    /** WAV, Ogg Vorbis, Opus, MP3 or FLAC. Use it with ctx.playSound. */
    sound(path: string, opts?: SoundFileOptions): SoundAsset;
    /** TTF, OTF, TTC, OTC, WOFF, WOFF2 or BMFont (.fnt with its pictures, which become outlines). Its key is a font name for labels and canvas text once the modules have loaded. */
    font(path: string, opts?: FontFileOptions): FontAsset;
    /** Any file as it is: tables, dialogues, levels in a format of your own. Read it with ctx.readText or ctx.readData. */
    data(path: string, opts?: Pick<AssetFileOptions, "key" | "input">): DataAsset;
  };
)";
}

void emitGpuDts(std::ostream& out, const std::vector<ShaderCompileRequest>& operators) {
    out << "  /** Slang programs of the project's C++ extensions. Compile one with ctx.compileShader(gpu.name), then use its name in passes, renderTexture or materials. */\n";
    out << "  export const gpu: {\n";
    for (const auto& s : operators) {
        const auto names = [&](const char* field, const auto& list) {
            if (list.empty()) return;
            out << " readonly " << field << ": readonly [";
            for (std::size_t i = 0; i < list.size(); ++i) out << (i ? ", " : "") << '"' << list[i] << '"';
            out << "];";
        };
        const auto textures = [&](const char* field, const auto& list) {
            if (list.empty()) return;
            out << " readonly " << field << ": {";
            for (const auto& t : list) out << " readonly " << tsPropName(t.name) << ": \"" << render::nameOf(t.kind) << "\";";
            out << " };";
        };
        out << "    readonly " << tsPropName(s.name) << ": ShaderDesc & { readonly name: \"" << s.name << "\"; readonly mode: \"" << render::nameOf(s.mode) << "\";";
        const auto typed = [&](const char* field, const auto& list) {
            if (list.empty()) return;
            out << " readonly " << field << ": {";
            for (const auto& t : list) out << " readonly " << tsPropName(t.name) << ": \"" << render::nameOf(t.type) << "\";";
            out << " };";
        };
        typed("uniforms", s.uniforms);
        typed("outputs", s.outputs);
        names("hooks", shaderHookNames(s.hooks));
        textures("textures", s.textures);
        names("buffers", s.buffers);
        textures("storageTextures", s.storageTextures);
        out << " };\n";
    }
    out << "  };\n";
}

void emitGeometryDts(std::ostream& out, const content::Registry& registry) {
    out << R"(  /** What geometry.* returns. Give it to ctx.createMesh or gen.mesh, or change the arrays first. */
  export interface Mesh { positions: Float32Array; normals?: Float32Array; uvs?: Float32Array; colors?: Float32Array; tangents?: Float32Array; indices: Uint32Array; submeshes?: SubmeshDesc[]; skin?: MeshSkin; morphs?: MeshMorph[]; }
  export interface MeshSkin { joints: Uint16Array; weights: Float32Array; binds: Uint32Array; inverse: Float32Array; }
  export interface MeshMorph { name: string; channel: number; first: number; positions: Float32Array; normals?: Float32Array; tangents?: Float32Array; }
  /** What ctx.readMesh returns: every array there is, and the attributes of its own that the mesh has. createMesh and gen.mesh take it back. */
  export interface ReadMesh extends Mesh { uvs1?: Float32Array; topology?: MeshTopology; attributes?: Record<string, { data: Float32Array | Uint32Array | Uint16Array | Uint8Array; format: VertexAttributeFormat; components: 1 | 2 | 3 | 4 }>; }
  export interface RayHit { distance: number; point: Vec3; /** Of the flat triangle, whichever side was hit. */ normal: Vec3; uv: Vec2; /** Barycentric weights of the triangle's corners. */ weights: Vec3; triangle: number; }
  /** Meshes made at once, at load time or in a step. The generators take the same parameters as gen.*. */
  export const geometry: {
)";
    for (const auto& [name, op] : registry.operators()) {
        if (!content::Registry::immediate(op)) continue;
        if (!op.summary.empty()) out << "    /** " << op.summary << " */\n";
        out << "    " << name << "(params?: { " << operatorParamsDts(op) << "}): Mesh;\n";
    }
    out << R"(    /** One mesh from many. Missing normals and tangents are computed. separateSlots gives each part its own material slots. */
    merge(meshes: readonly StandardMeshDesc[], opts?: { separateSlots?: boolean }): Mesh;
    transform(mesh: StandardMeshDesc, transform: TransformData | Mat4): Mesh;
    /** Normals weighted by area; vertices that share an index are smoothed. */
    normals(mesh: StandardMeshDesc): Mesh;
    /** Tangents for normal maps, along the texture's u direction. */
    tangents(mesh: StandardMeshDesc): Mesh;
    /** Nearest triangle hit, in the mesh's own space. Tests every triangle. */
    raycast(mesh: MeshDesc, ray: Ray, opts?: { maxDistance?: number; backFaces?: boolean }): RayHit | null;
  };

)";
}

void emitLibraryDts(std::ostream& out) {
    out << R"(  /** Vectors, quaternions and matrices are plain arrays that go straight into components, uniforms and meshes. Functions return new values. */
  export type Vec2 = [number, number];
  export type Vec3 = [number, number, number];
  export type Vec4 = [number, number, number, number];
  /** x, y, z, w */
  export type Quat = [number, number, number, number];
  /** Column by column, as { type: "mat4" } uniforms expect; multiply a point as mul(m, float4(p, 1)). */
  export type Mat4 = [number, number, number, number, number, number, number, number, number, number, number, number, number, number, number, number];
  export interface Ray { origin: Vec3; direction: Vec3; }
  export interface Box3 { min: Vec3; max: Vec3; }
  export type ReadonlyVec2 = readonly [number, number];
  export type ReadonlyVec3 = readonly [number, number, number];
  export type ReadonlyVec4 = readonly [number, number, number, number];

  export const Scalar: {
    clamp(value: number, low: number, high: number): number;
    lerp(a: number, b: number, t: number): number;
    inverseLerp(a: number, b: number, value: number): number;
    /** Moves value from the range a..b to c..d. */
    remap(value: number, a: number, b: number, c: number, d: number): number;
    smoothstep(low: number, high: number, value: number): number;
    /** Approaches `to` at the same speed whatever dt is. */
    damp(from: number, to: number, rate: number, dt: number): number;
    radians(degrees: number): number; degrees(radians: number): number;
  };
  interface VectorMath<V, R> {
    add(a: R, b: R): V; sub(a: R, b: R): V;
    /** Component by component. */
    mul(a: R, b: R): V;
    scale(a: R, factor: number): V;
    /** a + b * factor */
    addScaled(a: R, b: R, factor: number): V;
    negate(a: R): V; dot(a: R, b: R): number;
    length(a: R): number; lengthSquared(a: R): number; distance(a: R, b: R): number;
    /** Zero stays zero. */
    normalize(a: R): V;
    lerp(a: R, b: R, t: number): V; min(a: R, b: R): V; max(a: R, b: R): V;
    equals(a: R, b: R, tolerance?: number): boolean;
  }
  export const Vec2: VectorMath<Vec2, ReadonlyVec2> & { of(x?: number, y?: number): Vec2; cross(a: ReadonlyVec2, b: ReadonlyVec2): number; rotate(a: ReadonlyVec2, angle: number): Vec2; angle(a: ReadonlyVec2): number };
  export const Vec3: VectorMath<Vec3, ReadonlyVec3> & { of(x?: number, y?: number, z?: number): Vec3; cross(a: ReadonlyVec3, b: ReadonlyVec3): Vec3; reflect(a: ReadonlyVec3, normal: ReadonlyVec3): Vec3; angle(a: ReadonlyVec3, b: ReadonlyVec3): number };
  export const Vec4: VectorMath<Vec4, ReadonlyVec4> & { of(x?: number, y?: number, z?: number, w?: number): Vec4 };
  export const Quat: {
    identity(): Quat;
    /** Applies b first, then a. */
    multiply(a: ReadonlyVec4, b: ReadonlyVec4): Quat;
    invert(q: ReadonlyVec4): Quat; normalize(q: ReadonlyVec4): Quat; dot(a: ReadonlyVec4, b: ReadonlyVec4): number;
    rotate(q: ReadonlyVec4, v: ReadonlyVec3): Vec3;
    fromAxisAngle(axis: ReadonlyVec3, angle: number): Quat;
    /** Radians. Turns around y (yaw), then around the turned x (pitch), then around the turned z (roll). */
    fromEuler(x: number, y: number, z: number): Quat;
    toEuler(q: ReadonlyVec4): Vec3;
    /** Shortest turn from one direction to another. */
    fromTo(from: ReadonlyVec3, to: ReadonlyVec3): Quat;
    /** Points -Z, the front of cameras, lights and models, along direction. */
    look(direction: ReadonlyVec3, up?: ReadonlyVec3): Quat;
    slerp(a: ReadonlyVec4, b: ReadonlyVec4, t: number): Quat;
    angle(a: ReadonlyVec4, b: ReadonlyVec4): number;
  };
  export const Mat4: {
    identity(): Mat4;
    /** Applies b first, then a. */
    multiply(a: readonly number[], b: readonly number[]): Mat4;
    compose(position: ReadonlyVec3, rotation: ReadonlyVec4, scale?: ReadonlyVec3): Mat4;
    fromTransform(transform: TransformData): Mat4;
    decompose(m: readonly number[]): TransformState;
    transpose(m: readonly number[]): Mat4;
    /** Null when the matrix has no inverse. */
    invert(m: readonly number[]): Mat4 | null;
    transformPoint(m: readonly number[], point: ReadonlyVec3): Vec3; transformDirection(m: readonly number[], direction: ReadonlyVec3): Vec3;
    /** World to view space of an eye that looks at target. */
    lookAt(eye: ReadonlyVec3, target: ReadonlyVec3, up?: ReadonlyVec3): Mat4;
    /** Depth 0 at near and 1 at far, y up. */
    perspective(fovY: number, aspect: number, near: number, far: number): Mat4;
    orthographic(width: number, height: number, near: number, far: number): Mat4;
  };
  /** Every test returns the distance along the ray in units of its direction, or null for a miss. */
  export const Ray: {
    of(origin: ReadonlyVec3, direction: ReadonlyVec3): Ray;
    at(ray: Ray, distance: number): Vec3;
    /** Through a point of a camera's picture: x and y run from 0 to 1 from the top left. */
    fromCamera(camera: TransformData, lens: LensData, x: number, y: number, aspect: number): Ray;
    plane(ray: Ray, point: ReadonlyVec3, normal: ReadonlyVec3): number | null;
    sphere(ray: Ray, center: ReadonlyVec3, radius: number): number | null;
    box(ray: Ray, box: Box3): number | null;
    triangle(ray: Ray, a: ReadonlyVec3, b: ReadonlyVec3, c: ReadonlyVec3): number | null;
  };
  export const Box3: {
    empty(): Box3;
    /** Points as a list or as flat x, y, z numbers such as Mesh.positions. */
    fromPoints(points: readonly ReadonlyVec3[] | readonly number[] | Float32Array): Box3;
    fromCenter(center: ReadonlyVec3, size: ReadonlyVec3): Box3;
    isEmpty(box: Box3): boolean; center(box: Box3): Vec3; size(box: Box3): Vec3;
    union(a: Box3, b: Box3): Box3; include(box: Box3, point: ReadonlyVec3): Box3; grow(box: Box3, amount: number): Box3;
    contains(box: Box3, point: ReadonlyVec3): boolean; intersects(a: Box3, b: Box3): boolean;
    /** Box around the transformed box. */
    transform(box: Box3, m: readonly number[]): Box3;
  };

  /** Random numbers that repeat for the same seed on every machine. In systems, ctx.random is seeded by the session instead. */
  export class SeededRng {
    constructor(seed?: number | bigint | string);
    /** 0 up to but not including 1. */
    next(): number;
    uint32(): number;
    float(min: number, max: number): number;
    /** Both ends included. */
    int(min: number, max: number): number;
    bool(chance?: number): boolean;
    pick<T>(items: readonly T[]): T;
    /** A shuffled copy. */
    shuffle<T>(items: readonly T[]): T[];
    gaussian(mean?: number, deviation?: number): number;
    inCircle(radius?: number): Vec2; onSphere(radius?: number): Vec3; inSphere(radius?: number): Vec3;
    /** An independent generator; the same name gives the same one until this generator advances. */
    fork(name: string): SeededRng;
    /** Four numbers to store, for example in a component, and to put back later. */
    state: Vec4;
  }
  /** Points along curves, for 2D and 3D points alike. */
  export const Curve: {
    /** Cubic pieces: start, control, control, end, then control, control, end for each further piece. */
    bezier<P extends Vec2 | Vec3>(points: readonly P[], segments?: number): P[];
    /** A smooth line through all points. A closed one does not repeat its first point. */
    catmullRom<P extends Vec2 | Vec3>(points: readonly P[], opts?: { segments?: number; closed?: boolean }): P[];
    length(points: readonly (Vec2 | Vec3)[], closed?: boolean): number;
    /** The same line with evenly spaced points. */
    resample<P extends Vec2 | Vec3>(points: readonly P[], count: number, closed?: boolean): P[];
  };

)";
    out << R"dts(  export type DataFormat = Exclude<PixelFormat, "d32f">;
  export type DataPixels = Uint8Array | Int8Array | Uint16Array | Int16Array | Uint32Array | Int32Array | Float32Array;
  /** Pixels as numbers. Change `pixels` directly or through set and fill, then pass it to createTexture, replaceTexture or gen.image. */
  export class DataTexture {
    constructor(desc: { width: number; height: number; format?: DataFormat; /** True when the values are colours for the screen rather than data. Default false. */ srgb?: boolean; /** "2dArray" and "cube" have layers, "3d" has a depth. Default "2d". */ dimension?: TextureDimension; layers?: number; depth?: number; pixels?: DataPixels });
    readonly width: number; readonly height: number; readonly dimension: TextureDimension; /** Layers, faces or depth. */ readonly layers: number; readonly format: DataFormat; readonly srgb: boolean;
    /** As stored. Formats that end with f and 16 bits hold half floats; rg11b10f and rgb10a2 have one word for each texel. */
    readonly pixels: DataPixels;
    /** Channels as numbers: whole numbers for formats ending with ui or i, 0..1 for others without f. z is a layer or a slice. */
    get(x: number, y: number, z?: number): number[];
    set(x: number, y: number, value: number | readonly number[], z?: number): void;
    fill(value: number | readonly number[] | ((x: number, y: number, z: number) => number | readonly number[])): this;
  }
  /** "#rgb", "#rrggbb", "#rrggbbaa", "rgb(...)", "hsl(...)", a basic colour name, or 0..1 numbers. sRGB, as in an image editor. */
  export type CanvasColor = string | ReadonlyVec3 | ReadonlyVec4;
  export interface CanvasGradient { addColorStop(offset: number, color: CanvasColor): this; }
  export interface CanvasTextOptions { /** Wraps lines longer than this many pixels. */ maxWidth?: number; lineHeight?: number; letterSpacing?: number; features?: string; direction?: "auto" | "ltr" | "rtl"; language?: string; breakWords?: boolean; }
  /** Like TextSpan of a label, with a colour of the canvas. */
  export type CanvasText = string | readonly (string | (Omit<TextSpan, "color" | "outline" | "shadow"> & { color?: CanvasColor }))[];
  /**
   * A picture drawn by the script, like an HTML canvas: y points down and drawing happens at once.
   * Pass it to createTexture, replaceTexture or gen.image; after more drawing, replaceTexture updates the texture.
   */
  export class CanvasTexture {
    constructor(width: number, height: number);
    readonly width: number; readonly height: number;
    /** RGBA, 4 bytes per pixel, from the top left. */
    readonly pixels: Uint8Array;
    fillStyle: CanvasColor | CanvasGradient; strokeStyle: CanvasColor | CanvasGradient; globalAlpha: number;
    lineWidth: number; lineCap: "butt" | "round" | "square"; lineJoin: "miter" | "round" | "bevel"; miterLimit: number;
    /** A name from "fonts" in project.haniya; empty is the default font. */
    font: string; fontSize: number; /** In multiples of fontSize. */ lineHeight: number;
    textAlign: TextAlign; textBaseline: "alphabetic" | "top" | "middle" | "bottom";
    save(): void; restore(): void;
    translate(x: number, y: number): void; scale(x: number, y?: number): void; rotate(angle: number): void;
    transform(a: number, b: number, c: number, d: number, e: number, f: number): void; resetTransform(): void;
    beginPath(): void; closePath(): void; moveTo(x: number, y: number): void; lineTo(x: number, y: number): void;
    quadraticCurveTo(cx: number, cy: number, x: number, y: number): void;
    bezierCurveTo(ax: number, ay: number, bx: number, by: number, x: number, y: number): void;
    arc(x: number, y: number, radius: number, from: number, to: number, counterclockwise?: boolean): void;
    ellipse(x: number, y: number, radiusX: number, radiusY: number, rotation: number, from: number, to: number, counterclockwise?: boolean): void;
    rect(x: number, y: number, width: number, height: number): void;
    /** One radius, or [topLeft, topRight, bottomRight, bottomLeft]. */
    roundRect(x: number, y: number, width: number, height: number, radius?: number | readonly number[]): void;
    fill(rule?: "nonzero" | "evenodd"): void; stroke(): void;
    /** Limits all later drawing to the path, until restore. */
    clip(rule?: "nonzero" | "evenodd"): void;
    fillRect(x: number, y: number, width: number, height: number): void; strokeRect(x: number, y: number, width: number, height: number): void;
    clearRect(x: number, y: number, width: number, height: number): void;
    /** Sets every pixel. Transparent by default. */
    clear(color?: CanvasColor): void;
    createLinearGradient(x0: number, y0: number, x1: number, y1: number): CanvasGradient;
    createRadialGradient(x0: number, y0: number, r0: number, x1: number, y1: number, r1: number): CanvasGradient;
    /** Emoji and the like have the colours of their font. */
    fillText(text: CanvasText, x: number, y: number, opts?: CanvasTextOptions): void;
    strokeText(text: CanvasText, x: number, y: number, opts?: CanvasTextOptions): void;
    measureText(text: CanvasText, opts?: CanvasTextOptions): { width: number; height: number; lines: number; /** Characters that no font has. */ missing: number; ascent: number; descent: number };
    /** At x, y in its own size; scaled to a rectangle; or a source rectangle into a destination rectangle. */
    drawImage(image: { readonly width: number; readonly height: number; readonly pixels: ArrayBufferView }, x: number, y: number, width?: number, height?: number): void;
    drawImage(image: { readonly width: number; readonly height: number; readonly pixels: ArrayBufferView }, sx: number, sy: number, sw: number, sh: number, x: number, y: number, width: number, height: number): void;
  }

)dts";
}

}  // namespace haniya::script
