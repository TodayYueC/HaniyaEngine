/** How sprites and tiles look. All share one mesh; what they are is in MeshInstance.params: the frame, and flips, fill and glow in one number, then the size. */
import { defineShader, type ShaderDesc } from "@haniya/engine";

const common = `
struct Frame { float4 texels, box; float page, unit; float2 size; float4 border; float2 pivot; float tile, spare; };
Frame frameOf(uint i) { return buffer_frames.Load<Frame>(i * 80); }

void vertex(inout VertexInput v, DrawContext ctx) {
    if (v.uv1.y > 0.5) return;  // A tile: uv is a place in its picture, uv1.x its frame.
    float4 p = ctx.instanceParams;
    if (p.y < 0.0) { v.position = float3(0, 0, 0); return; }
    uint flags = uint(p.y);
    Frame f = frameOf(uint(p.x));
    float2 c = v.uv, at;
    float mode = 2.0;
    if (p.z == 0.0 && p.w == 0.0) {
        at = lerp(f.box.xy, f.box.zw, c) * f.unit;
        v.uv = float2(lerp(f.texels.x, f.texels.z, c.x), lerp(f.texels.w, f.texels.y, c.y));
    } else {
        float2 size = float2(p.z != 0.0 ? p.z : f.size.x * f.unit, p.w != 0.0 ? p.w : f.size.y * f.unit);
        if ((flags & 4u) != 0u || any(f.border > 0.0)) {
            at = (c - f.pivot / f.size) * size;
            v.uv = float2(c.x, 1.0 - c.y) * abs(size) / f.unit;  // Texels from the upper left corner; the surface cuts them.
            mode = 3.0;
        } else {
            at = lerp(f.box.xy, f.box.zw, c) * size / f.size;
            v.uv = float2(lerp(f.texels.x, f.texels.z, c.x), lerp(f.texels.w, f.texels.y, c.y));
        }
    }
    if ((flags & 1u) != 0u) at.x = -at.x;
    if ((flags & 2u) != 0u) at.y = -at.y;
    v.position = float3(at, 0.0);
    v.uv1 = float2(p.x, mode);
}

// A place in the page, for a pixel that covers so many texels. Pixel art stays sharp between texels and is smooth only across their edges.
float4 pageColor(float2 at, float2 cover, Frame f) {
    if (u.pixels) {
        float2 wide = clamp(cover, 1e-4, 1.0), seam = floor(at + 0.5);
        at = seam + clamp((at - seam) / wide, -0.5, 0.5);
    }
    float level = clamp(log2(max(max(cover.x, cover.y), 1.0)), 0.0, u.levels);
    if (f.tile > 0.5) {
        // Not further than its own edge, however small it is drawn.
        float2 inset = min(max(1.5 * exp2(level) - u.around, 0.5), (f.texels.zw - f.texels.xy) * 0.5);
        at = clamp(at, f.texels.xy + inset, f.texels.zw - inset);
    }
    return sampleLevel_pages(float3(at / u.page, f.page), level);
}
float4 bumpAt(float2 at, float2 cover, Frame f) { return sampleLevel_bumps(float3(at / u.page, f.page), clamp(log2(max(max(cover.x, cover.y), 1.0)), 0.0, u.levels)); }

// Where a place of a stretched picture is in the picture itself, along one side, and how many texels of it one step there makes.
float2 cut(float at, float whole, float low, float high, float own, bool tiled) {
    float middle = own - low - high, room = max(whole - low - high, 0.0), squeeze = min(whole / max(low + high, 1e-4), 1.0);
    if (at < low * squeeze) return float2(at, 1.0) / squeeze;
    if (at > whole - high * squeeze) return float2(own - (whole - at) / squeeze, 1.0 / squeeze);
    float t = at - low, step = tiled ? 1.0 : middle / max(room, 1e-4);
    // Where the middle begins anew, nothing of the border beside it in the picture may be seen.
    float edge = tiled ? min(0.5, middle * 0.5) : 0.0;
    return float2(low + clamp(tiled ? frac(t / max(middle, 1e-4)) * middle : t * step, edge, middle - edge), step);
}

struct SpriteInfo {
    float2 texel;   // The place in its page,
    float2 cover;   // and how many texels a pixel covers there.
    float2 local;   // 0..1 over the whole picture, from the upper left corner.
    Frame frame;
    float glow;
    float2 toRight, toTop;  // How far one unit to the right and up in the world goes in the page, in texels.
};
// The picture beside this pixel: for outlines and blurs.
float4 spriteAt(SpriteInfo i, float2 texelsAway) {
    float2 at = i.texel + texelsAway;
    if (any(at < i.frame.texels.xy) || any(at > i.frame.texels.zw)) return float4(0, 0, 0, 0);
    return pageColor(at, i.cover, i.frame);
}
`;

const surface = (look: string, lighting: string) => `
${look}
void surface(inout Surface s, SurfaceContext ctx) {
    SpriteInfo i;
    i.frame = frameOf(uint(s.uv1.x + 0.5));
    Frame f = i.frame;
    float2 dx = ddx(s.uv), dy = ddy(s.uv);
    i.cover = sqrt(dx * dx + dy * dy);
    uint mode = uint(s.uv1.y + 0.5), flags = uint(max(s.instance.y, 0.0));
    i.glow = float((flags >> 3) & 4095u) / 16.0;
    bool lit = flags < 32768u;
    float2 texel = s.uv;
    bool inside = true;
    if (mode == 1u) texel += f.texels.xy;
    else if (mode == 3u) {
        float2 whole = float2(s.instance.z != 0.0 ? abs(s.instance.z) / f.unit : f.size.x, s.instance.w != 0.0 ? abs(s.instance.w) / f.unit : f.size.y);
        bool tiled = (flags & 4u) != 0u;
        float2 x = cut(s.uv.x, whole.x, f.border.x, f.border.z, f.size.x, tiled), y = cut(s.uv.y, whole.y, f.border.y, f.border.w, f.size.y, tiled);
        texel = float2(x.x, y.x);
        i.cover *= float2(x.y, y.y), dx *= float2(x.y, y.y), dy *= float2(x.y, y.y);
        // What was cut away around the picture is empty.
        texel += f.texels.xy - float2(f.box.x + f.pivot.x, f.size.y - (f.box.w + f.pivot.y));
        inside = all(texel >= f.texels.xy) && all(texel <= f.texels.zw);
        float2 half2 = min((f.texels.zw - f.texels.xy) * 0.5, 0.5);
        texel = clamp(texel, f.texels.xy + half2, f.texels.zw - half2);
    }
    i.texel = texel;
    i.local = (texel - f.texels.xy + float2(f.box.x + f.pivot.x, f.size.y - (f.box.w + f.pivot.y))) / f.size;
    float3 px = ddx(s.position), py = ddy(s.position);
    float turn = px.x * py.y - px.y * py.x;
    turn = abs(turn) < 1e-20 ? 1e-20 : turn;
    i.toRight = (dx * py.y - dy * px.y) / turn;
    i.toTop = (dy * px.x - dx * py.x) / turn;
    s.albedo *= inside ? pageColor(texel, i.cover, f) : float4(0, 0, 0, 0);
    float3 bump = float3(0, 0, 1);
    if (u.bumpy) {
        bump = bumpAt(texel, i.cover, f).xyz * 2.0 - 1.0;
        // As its picture is turned: x of the normal along growing u, y against growing v.
        float2 along = normalize(float2(i.toRight.x, i.toTop.x) + 1e-12), up = -normalize(float2(i.toRight.y, i.toTop.y) + 1e-12);
        bump = normalize(float3(along * bump.x + up * bump.y, max(bump.z, 0.01)));
    }
    ${look ? "look(s, i, ctx);" : ""}
    ${lighting === "2d" ? `
    if (lit && u.kit2d_on > 0.5) {
        float2 at = (s.position.xy - u.kit2d_area.xy) * u.kit2d_area.zw;
        at.y = 1.0 - at.y;
        float4 light = sampleLevel_light(at, 0.0), from = sampleLevel_lightFrom(at, 0.0);
        // from.xyz is where light comes from, times how much there is.
        float facing = from.w > 1e-5 ? min(max(dot(bump, from.xyz), 0.0) / max(from.z, from.w * 0.2), 4.0) : 1.0;
        s.albedo.rgb *= u.kit2d_ambient + light.rgb * facing + i.glow;
    } else s.albedo.rgb *= max(i.glow, 1.0);` : lighting === "scene" ? `
    s.normal = u.bumpy ? normalize(float3(bump.xy, 0) + s.normal * bump.z) : s.normal;
    s.emissive += s.albedo.rgb * i.glow;` : "s.albedo.rgb *= max(i.glow, 1.0);"}
}
`;

export interface LookCode extends Pick<ShaderDesc, "uniforms" | "textures"> { code?: string; lighting: "2d" | "scene" | "none"; }

/** The shader of a look; name is that for messages. */
export function spriteShader(name: string, look: LookCode): string {
  return defineShader({
    name, mode: "hooks", hooks: ["vertex", "surface"], buffers: ["frames"],
    uniforms: { page: "vec2", pixels: "bool", bumpy: "bool", levels: "float", around: "float", kit2d_area: "vec4", kit2d_on: "float", kit2d_ambient: "vec3", ...look.uniforms },
    textures: { pages: "2dArray", bumps: "2dArray", ...(look.lighting === "2d" ? { light: "2d", lightFrom: "2d" } as const : {}), ...(Array.isArray(look.textures) ? Object.fromEntries(look.textures.map((t: string) => [t, "2d" as const])) : look.textures) },
    code: common + surface(look.code ?? "", look.lighting),
  });
}
