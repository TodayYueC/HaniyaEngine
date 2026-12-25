/** Light in the plane: what each lamp reaches is found in a table of distances, one row for each, and added up in a picture that sprites and maps are lit by. */
import { defineShader, defineSystem, ext, Lens, Transform, type BufferHandle, type StepContext, type TextureHandle, type Vec4 } from "@haniya/engine";
import { Light2D, Occluder2D } from "./components";

export interface LightSettings {
  /** What there is without any lamp: [0.05, 0.05, 0.15] is a night. White by default; with a Light2D, black. */ ambient?: readonly [number, number, number];
  /** Texels of the picture of light for a pixel of the screen: 0.5 by default. */ scale?: number;
  /** Which layers lamps light, as in MeshInstance.layers: 1 at first. Sprites and maps in none of them look as they do without a night, so an interface on layer 2 needs no `glow`. */ layers?: number;
  /** Directions in which shadows are looked for around each lamp, 2048 by default. */ directions?: number;
}
const kRows = 64;  // To begin with; more lamps make the table larger.
const settings: Required<Omit<LightSettings, "ambient">> & { ambient: readonly [number, number, number] | undefined } = { ambient: undefined, scale: 0.5, layers: 1, directions: 2048 };
let textures: [TextureHandle, TextureHandle] | undefined, lamps: BufferHandle | undefined, lines: BufferHandle | undefined, orders: BufferHandle | undefined;
let lampRoom = 0, lineRoom = 0, size: [number, number] = [1, 1], drawn = "", before: Vec4 | undefined, on = false;

const lampCode = `
struct Lamp { float2 at; float radius, falloff; float3 color; float turn; float half2, soft, size, height; float shadows, a, b, c; };
Lamp lampOf(uint i) { return buffer_lamps.Load<Lamp>(i * 64); }
`;
// Lines become boxes over the directions they cover; what is kept is the least distance at which light ends.
const shadowShader = defineShader({
  name: "kit2d.shadow", mode: "raw", buffers: ["lines"], uniforms: { rows: "float" }, outputs: { reach: "float" },
  code: `
struct Line { float2 a, b; float from, to, row, more; };
struct Edge { float4 at : SV_Position; float turn : TURN; nointerpolation float2 a : A; nointerpolation float2 b : B; nointerpolation float more : MORE; };
static const float kPi = 3.14159265;
[shader("vertex")] Edge vsMain(uint vertex : SV_VertexID) {
    bindMaterial(0u);
    Line l = buffer_lines.Load<Line>(vertex / 6 * 32);
    const float2 corners[6] = {float2(0, 0), float2(1, 0), float2(1, 1), float2(0, 0), float2(1, 1), float2(0, 1)};
    float2 c = corners[vertex % 6];
    Edge e;
    e.turn = lerp(l.from, l.to, c.x);
    e.at = float4(e.turn / kPi, 1.0 - (l.row + c.y) / u.rows * 2.0, 0.5, 1.0);
    e.a = l.a, e.b = l.b, e.more = l.more;
    return e;
}
[shader("fragment")] Outputs fsMain(Edge e) {
    float2 way = float2(cos(e.turn), sin(e.turn)), d = e.b - e.a;
    float under = way.x * d.y - way.y * d.x;
    Outputs o;
    o.reach = abs(under) < 1e-9 ? 1e9 : abs((e.a.x * d.y - e.a.y * d.x) / under) + e.more;
    return o;
}`,
});
const lampShader = defineShader({
  name: "kit2d.lamp", mode: "raw", buffers: ["lamps"], textures: { reach: "2d" }, uniforms: { kit2d_area: "vec4" }, outputs: { light: "vec4", from: "vec4" },
  code: `${lampCode}
struct Spot { float4 at : SV_Position; float2 away : AWAY; nointerpolation uint lamp : LAMP; };
static const float kPi = 3.14159265;
[shader("vertex")] Spot vsMain(uint vertex : SV_VertexID, uint instance : SV_VulkanInstanceID) {
    bindMaterial(0u);
    Lamp l = lampOf(instance);
    const float2 corners[6] = {float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1)};
    Spot s;
    s.away = corners[vertex % 6] * l.radius;
    s.at = float4((l.at + s.away - u.kit2d_area.xy) * u.kit2d_area.zw * 2.0 - 1.0, 0.5, 1.0);
    s.lamp = instance;
    return s;
}
// How much of the lamp is seen in a direction: 1 where light still goes further than this.
float seen(float turn, uint row, float distance, float width) {
    int2 whole = extent_reach();
    float x = (turn / (2.0 * kPi) + 0.5) * whole.x - 0.5, first = floor(x), part = x - first;
    int a = int(first) & (whole.x - 1), b = (a + 1) & (whole.x - 1);
    float2 r = float2(load_reach(int2(a, row), 0).r, load_reach(int2(b, row), 0).r);
    return lerp(smoothstep(distance - width, distance + width, r.x), smoothstep(distance - width, distance + width, r.y), part);
}
[shader("fragment")] Outputs fsMain(Spot s) {
    bindMaterial(0u);
    Lamp l = lampOf(s.lamp);
    float distance = length(s.away), turn = atan2(s.away.y, s.away.x);
    if (distance >= l.radius) discard;
    float much = pow(1.0 - distance / l.radius, l.falloff);
    if (l.half2 < kPi) {
        float off = abs(turn - l.turn);
        off = min(off, abs(2.0 * kPi - off));
        much *= 1.0 - smoothstep(l.half2 - l.soft, l.half2 + 1e-4, off);
    }
    if (l.shadows > 0.5 && much > 0.0) {
        // The lamp is as wide as it is seen from here.
        float wide = atan2(l.size, max(distance, 1e-3)), pixel = max(length(ddx(s.away)), length(ddy(s.away))), sum = 0.0;
        const int taps = 9;
        for (int i = 0; i < taps; ++i) sum += seen(turn + wide * (float(i) / float(taps - 1) * 2.0 - 1.0), s.lamp, distance, pixel);
        much *= sum / float(taps);
    }
    Outputs o;
    o.light = float4(l.color * much, 0.0);
    float strong = max(o.light.r, max(o.light.g, o.light.b));
    o.from = float4(normalize(float3(-s.away, max(l.height, 1e-3))) * strong, strong);
    return o;
}`,
});

/** Where light falls, and where it comes from; a white pixel until the first lamp shines. */
export function lightTextures(ctx: StepContext): readonly [TextureHandle, TextureHandle] {
  return (textures ??= ["light", "from"].map((name) => ctx.createTexture({ name: `kit2d ${name}`, width: 1, height: 1, format: "rgba16f", usage: ["sampled", "renderTarget"], filter: "linear", wrap: "clamp" })) as [TextureHandle, TextureHandle]);
}

const area: Vec4 = [0, 0, 0, 0];
defineSystem({
  name: "kit2d.see", phase: "PostGame", reads: [Light2D, Lens, Transform], writes: [], after: ["kit2d.follow"],
  run(ctx) {
    // All that cameras see of the plane where there is light, also while the picture moves between two steps.
    const now: Vec4 = [Infinity, Infinity, -Infinity, -Infinity], window = [ctx.input.width, ctx.input.height] as const;
    let pixels = 0;
    ctx.query([Lens, Transform], (q) => {
      const l = q.Lens;
      for (let i = 0; i < q.count; ++i) {
        if (!(l.layers[i]! & settings.layers)) continue;
        const m = ctx.worldMatrix(q.entities[i] as never), part = l.viewport.subarray(i * 4, i * 4 + 4), aspect = (window[0] * part[2]!) / (window[1] * part[3]!);
        // How high the picture is where the plane is.
        const high = (l.orthographic[i] ? l.height[i]! : 2 * Math.tan(l.fovY[i]! / 2) * Math.abs(m[14])) / 2, wide = high * aspect;
        const x = Math.abs(m[0]) * wide + Math.abs(m[4]) * high, y = Math.abs(m[1]) * wide + Math.abs(m[5]) * high;
        now[0] = Math.min(now[0], m[12] - x), now[1] = Math.min(now[1], m[13] - y), now[2] = Math.max(now[2], m[12] + x), now[3] = Math.max(now[3], m[13] + y);
        pixels = Math.max(pixels, (window[1] * part[3]!) / (2 * high));
      }
    });
    if (!(window[1] > 0 && now[2] > now[0])) return;
    const b = before ?? now;
    before = [...now];
    // The same size as long as the camera only moves, and always at whole texels: light does not swim then.
    const texel = 1 / (pixels * settings.scale), side = (low: number, high: number) => Math.ceil(((high - low) / texel) * 1.1 / 16 + 2) * 16;
    const far = Math.abs(b[0] - now[0]) > now[2] - now[0] || Math.abs(b[1] - now[1]) > now[3] - now[1];  // A cut.
    const x0 = far ? now[0] : Math.min(now[0], b[0]), y0 = far ? now[1] : Math.min(now[1], b[1]);
    const w = Math.max(side(now[0], now[2]), side(x0, far ? now[2] : Math.max(now[2], b[2]))), h = Math.max(side(now[1], now[3]), side(y0, far ? now[3] : Math.max(now[3], b[3])));
    area[0] = (Math.floor(x0 / texel) - 8) * texel, area[1] = (Math.floor(y0 / texel) - 8) * texel, area[2] = w * texel, area[3] = h * texel;
    size = [w, h];
    ext.kit2d_lightsSeen(Float32Array.of(area[0], area[1], area[0] + area[2], area[1] + area[3]));
  },
});

const room = (have: number, need: number, least: number): number => (have && need <= have ? have : Math.max(least, 2 ** Math.ceil(Math.log2(need || 1))));
defineSystem({
  name: "kit2d.shine", phase: "PostGame", reads: [Light2D, Occluder2D], writes: [],
  run(ctx) {
    const table = ext.kit2d_lights();
    let any = table.length > 0 || settings.ambient !== undefined;
    if (!any) ctx.query([Light2D], (q) => { any ||= q.count > 0; });
    if ((!any && !on) || !area[2]) return;  // No window yet, or none at all.
    if (any !== on) ctx.setUniforms({ kit2d_on: any ? 1 : 0 }), (on = any);
    if (!any) { drawn = ""; ctx.setRenderPipeline(null, { part: "kit2d.lights" }); return; }
    const edges = ext.kit2d_lightLines(), count = table.length / 16, edgeCount = edges.length / 8;
    const [light, from] = lightTextures(ctx), key = [...size, room(lampRoom, count, kRows), room(lineRoom, edgeCount, 1024), settings.directions].join();
    ctx.setUniforms({ kit2d_area: [area[0], area[1], 1 / area[2], 1 / area[3]], kit2d_ambient: [...(settings.ambient ?? [0, 0, 0])] });
    if (key !== drawn) {
      const more = room(lampRoom, count, kRows), longer = room(lineRoom, edgeCount, 1024);
      if (more !== lampRoom) { if (lamps) ctx.releaseBuffer(lamps); lamps = ctx.createBuffer({ name: "kit2d lamps", size: more * 64, usage: ["storage", "transferDst"] }); }
      if (longer !== lineRoom) { if (lines) ctx.releaseBuffer(lines); lines = ctx.createBuffer({ name: "kit2d lines", size: longer * 32, usage: ["storage", "transferDst"] }); }
      orders ??= ctx.createBuffer({ name: "kit2d orders", size: 32, usage: ["indirect", "storage", "transferDst"] });
      lampRoom = more, lineRoom = longer;
      for (const t of [light, from]) ctx.replaceTexture(t, { width: size[0], height: size[1], format: "rgba16f", usage: ["sampled", "renderTarget"], filter: "linear", wrap: "clamp" });
      const add = { color: { src: "one", dst: "one" } } as const;
      ctx.setRenderPipeline({
        targets: [{ name: "kit2d.reach", width: settings.directions, height: lampRoom, format: "r32f" }],
        passes: [
          { name: "kit2d.shadow", slot: "offscreen", shader: shadowShader, uniforms: { rows: lampRoom }, buffers: { lines: lines! }, draw: { indirectBuffer: orders, indirectOffset: 0, indirectCount: 1 }, cull: "none", depthTest: false,
            outputs: { reach: { target: "kit2d.reach", clearColor: [1e9, 0, 0, 0], blend: { color: { src: "one", dst: "one", op: "min" } } } } },
          { name: "kit2d.lamps", slot: "offscreen", after: ["kit2d.shadow"], shader: lampShader, buffers: { lamps: lamps! }, textures: { reach: "kit2d.reach" }, draw: { indirectBuffer: orders, indirectOffset: 16, indirectCount: 1 }, cull: "none", depthTest: false,
            outputs: { light: { texture: light, clearColor: [0, 0, 0, 0], blend: add }, from: { texture: from, clearColor: [0, 0, 0, 0], blend: add } } },
        ],
      }, { part: "kit2d.lights" });
      drawn = key;
    }
    if (count) ctx.updateBuffer(lamps!, 0, table);
    if (edgeCount) ctx.updateBuffer(lines!, 0, edges);
    ctx.updateBuffer(orders!, 0, Uint32Array.of(edgeCount * 6, 1, 0, 0, 6, count, 0, 0));
  },
});

export const lights = {
  /** At the top level of a file or in a step. */
  configure(o: LightSettings): void {
    if (o.directions !== undefined && (!Number.isInteger(Math.log2(o.directions)) || o.directions < 16)) throw new RangeError(`lights.configure: directions is a power of two, not ${o.directions}`);
    if (o.scale !== undefined && !(o.scale > 0)) throw new RangeError(`lights.configure: scale is above 0, not ${o.scale}`);
    Object.assign(settings, o);
    ext.kit2d_litLayers(settings.layers | 0);
  },
  /** What there is without any lamp; null is full brightness, or black with a Light2D. For the time of the day. */
  ambient(color: readonly [number, number, number] | null): void { settings.ambient = color ?? undefined; },
  /** Points of a shape for Occluder2D.shape, without holes; it is 1 wide and high at size 1. */
  shape(name: string, points: readonly (readonly [number, number])[]): void { ext.kit2d_lightShape(name, Float32Array.from(points.flat())); },
  /** The picture of light, for looks and shaders of your own: rgb is how much of it lamps bring to a place, and `area` where it lies in the world: left, bottom, width and height. */
  picture(ctx: StepContext): { light: TextureHandle; from: TextureHandle; area: Vec4 } { const [light, from] = lightTextures(ctx); return { light, from, area: [...area] }; },
};
/** @internal */
export const unlit = (layers: number): number => (layers & settings.layers ? 0 : 32768);
/** @internal */
export const forgetLights = (): void => { before = undefined; drawn = ""; };
