#include "IblShaders.hpp"

#include <haniya/renderer/Bake.hpp>

namespace haniya::renderer {
namespace {
using render::UniformType;

// Names that a baked image has no answer for become ones that say so, at the line where they are used.
constexpr const char* still = R"(
#undef _HANIYA_PASS
#define _HANIYA_BAKED 1
#define passTime() a_baked_image_has_no_time
#define sceneDepth(uv) a_baked_image_has_no_scene_behind_it
#define sceneDepthSlot() a_baked_image_has_no_scene_behind_it
#define linearizeDepth(d) a_baked_image_has_no_scene_behind_it
)";
constexpr const char* noScene = R"(
#define source(uv) a_baked_image_has_no_scene_behind_it
#define sceneColorSlot() a_baked_image_has_no_scene_behind_it
)";

Error wrong(const ShaderSource& s, std::string message) { return {ErrorCode::InvalidValue, "shader." + s.name, std::move(message)}; }

ShaderSource passOf(ShaderSource source, const std::string& before, const std::string& after) {
    source.code = before + "#line 1 \"" + source.name + ".slang\"\n" + source.code + "\n#line 1 \"" + source.name + "-bake\"\n" + after;
    source.mode = ShaderMode::Pass;
    source.hooks = ShaderHook::None;
    source.params.clear();
    source.levels = false;
    return source;
}

constexpr const char* surfaceTypes = R"(
struct Surface {
    float3 position;
    float3 normal;
    float2 uv;
    float4 albedo;
    float3 emissive;
    float4 material;
    float metallic;
    float roughness;
    float occlusion;
    float2 uv1;
#ifdef _HANIYA_COAT
    float clearcoat;
    float clearcoatRoughness;
    float3 clearcoatNormal;
#endif
#ifdef _HANIYA_SHEEN
    float3 sheen;
    float sheenRoughness;
#endif
#ifdef _HANIYA_ANISOTROPY
    float anisotropy;
    float3 anisotropyDirection;
#endif
#ifdef _HANIYA_IRIDESCENCE
    float iridescence;
    float iridescenceThickness;
#endif
};
struct SurfaceContext {
    uint material;
    bool frontFace;
};
static float3 _haniyaAlong, _haniyaUp;
float3 bentNormal(Surface s, float3 v) { return normalize(_haniyaAlong * v.x + _haniyaUp * v.y + s.normal * v.z); }
)";

constexpr const char* surfaceBake = R"(
float4 effect(float2 uv) {
    Surface s;
    float3 t, b, n;
    s.uv = uv;
    s.uv1 = uv;
#ifdef _HANIYA_ON_MESH
    int2 at = int2(_haniyaPassPixel);
    float4 place = load_haniyaPlaces(at), along = load_haniyaTangents(at), uvs = load_haniyaCoordinates(at);
    if (place.w == 0.0)
        return float4(0.0, 0.0, 0.0, 0.0);
    s.position = place.xyz;
    n = load_haniyaNormals(at).xyz;
    t = along.xyz;
    b = cross(n, t) * along.w;
    s.uv = uvs.xy;
    s.uv1 = uvs.zw;
#else
    // Facing +Z, and for comparison facing up somewhere else.
    n = u.haniyaTurned ? float3(0.0, 1.0, 0.0) : float3(0.0, 0.0, 1.0);
    t = u.haniyaTurned ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
    b = cross(n, t);
    s.position = u.haniyaTurned ? float3(31.7, 5.3, -12.9) + t * (uv.x * 3.0) - b * (uv.y * 3.0) : t * (uv.x - 0.5) + b * (0.5 - uv.y);
#endif
    float4x4 first = u.haniyaStart, more = u.haniyaMore;
    s.albedo = first[0];
    s.metallic = first[1].x;
    s.roughness = first[1].y;
    s.occlusion = 1.0;
    s.emissive = first[2].rgb;
    s.material = first[3];
    s.normal = n;
#ifdef _HANIYA_FROM_0
    s.albedo *= sample_haniyaBaseColor(uv);
#endif
#ifdef _HANIYA_FROM_1
    float3 mapped = sample_haniyaNormal(uv).xyz * 2.0 - 1.0;
    if (mapped.z <= -1.0) mapped.z = sqrt(saturate(1.0 - dot(mapped.xy, mapped.xy)));
    s.normal = normalize(t * (mapped.x * first[1].w) + b * (mapped.y * first[1].w) + n * mapped.z);
#endif
#ifdef _HANIYA_FROM_2
    float4 mr = sample_haniyaMetallicRoughness(uv);
    s.roughness *= mr.g;
    s.metallic *= mr.b;
#endif
#ifdef _HANIYA_FROM_3
    s.occlusion = lerp(1.0, sample_haniyaOcclusion(uv).r, first[1].z);
#endif
#ifdef _HANIYA_FROM_4
    s.emissive *= sample_haniyaEmissive(uv).rgb;
#endif
#ifdef _HANIYA_COAT
    s.clearcoat = more[0].x;
    s.clearcoatRoughness = more[0].y;
    s.clearcoatNormal = n;
#endif
#ifdef _HANIYA_SHEEN
    s.sheen = more[1].rgb;
    s.sheenRoughness = more[1].w;
#endif
#ifdef _HANIYA_ANISOTROPY
    s.anisotropy = more[2].x;
    s.anisotropyDirection = t * more[2].y + b * more[2].z;
#endif
#ifdef _HANIYA_IRIDESCENCE
    s.iridescence = more[3].x;
    s.iridescenceThickness = more[3].z;
#endif
    SurfaceContext ctx;
    ctx.material = 0u;
    ctx.frontFace = true;
    _haniyaAlong = t;
    _haniyaUp = b;
    surface(s, ctx);
    if (u.haniyaMap == 0u) return s.albedo;
    if (u.haniyaMap == 2u) return float4(s.occlusion, s.roughness, s.metallic, 1.0);
    if (u.haniyaMap == 3u) return float4(s.emissive, 1.0);
#ifdef _HANIYA_COAT
    if (u.haniyaMap == 4u) return float4(s.clearcoat, s.clearcoatRoughness, 0.0, 1.0);
    if (u.haniyaMap == 5u) s.normal = s.clearcoatNormal;
#endif
#ifdef _HANIYA_SHEEN
    if (u.haniyaMap == 6u) return float4(s.sheen, s.sheenRoughness);
#endif
#ifdef _HANIYA_ANISOTROPY
    if (u.haniyaMap == 7u) {
        float2 way = float2(dot(s.anisotropyDirection, t), dot(s.anisotropyDirection, b));
        return float4(way / max(length(way), 1e-6) * 0.5 + 0.5, s.anisotropy, 1.0);
    }
#endif
#ifdef _HANIYA_IRIDESCENCE
    if (u.haniyaMap == 8u) return float4(s.iridescence, (s.iridescenceThickness - more[3].y) / max(more[3].z - more[3].y, 1e-3), 0.0, 1.0);
#endif
    float3 v = normalize(s.normal);
    return float4(float3(dot(v, t), dot(v, b), dot(v, n)) * 0.5 + 0.5, 1.0);
}
)";

constexpr const char* cubeBake = R"(
uint _haniyaFace() { return uint(_haniyaPassPixel.y) / pc.width; }
float3 _haniyaDirection(float2 inside) {
    float2 at = floor(_haniyaPassPixel) + inside;
    return cubeDir(_haniyaFace(), float2(at.x, at.y - float(_haniyaFace() * pc.width)) / float(pc.width));
}
)";

constexpr const char* skyBake = R"(
float4 effect(float2 uv) {
    float3 sum = float3(0.0, 0.0, 0.0);
    for (uint i = 0u; i < 4u; ++i)
        sum += clamp(_haniyaSkyAt(_haniyaDirection(float2(0.25 + 0.5 * float(i & 1u), 0.25 + 0.5 * float(i >> 1u)))), 0.0, 65000.0);
    return float4(sum * 0.25, 1.0);
}
)";

// As the renderer does it while a game runs, with many more samples.
constexpr const char* lightBake = R"(
float _haniyaLod(float pdf, uint samples) {
    float size = float(extent_haniyaSky().x);
    float texel = 4.0 * IBL_PI / (6.0 * size * size);
    return max(0.5 * log2(1.0 / (float(samples) * max(pdf, 1e-6) * texel)) + 1.0, 0.0);
}
)";
constexpr const char* irradianceBake = R"(
float4 effect(float2 uv) {
    float3 n = _haniyaDirection(float2(0.5, 0.5)), sum = float3(0.0, 0.0, 0.0);
    const uint samples = 2048u;
    for (uint i = 0u; i < samples; ++i) {
        float3 l = importanceSampleCosine(hammersley(i, samples), n);
        sum += sampleLevel_haniyaSky(l, _haniyaLod(dot(n, l) / IBL_PI, samples)).rgb;
    }
    return float4(min(sum / float(samples), 65000.0), 1.0);
}
)";
constexpr const char* reflectionsBake = R"(
float4 effect(float2 uv) {
    float3 n = _haniyaDirection(float2(0.5, 0.5));
    if (u.haniyaRoughness < 0.001)
        return float4(sampleLevel_haniyaSky(n, max(log2(float(extent_haniyaSky().x) / float(pc.width)), 0.0)).rgb, 1.0);
    float3 sum = float3(0.0, 0.0, 0.0);
    float weight = 0.0, a2 = pow(u.haniyaRoughness, 4.0);
    const uint samples = 1024u;
    for (uint i = 0u; i < samples; ++i) {
        float3 h = importanceSampleGGX(hammersley(i, samples), n, u.haniyaRoughness);
        float3 l = normalize(2.0 * dot(n, h) * h - n);
        float ndl = max(dot(n, l), 0.0);
        if (ndl > 0.0) {
            float ndh = saturate(dot(n, h)), d = ndh * ndh * (a2 - 1.0) + 1.0;
            sum += sampleLevel_haniyaSky(l, _haniyaLod(a2 / (4.0 * IBL_PI * d * d), samples)).rgb * ndl;
            weight += ndl;
        }
    }
    return float4(min(sum / max(weight, 1e-6), 65000.0), 1.0);
}
)";

constexpr const char* gradeBefore = R"(
static float4 _haniyaColor;
static bool _haniyaElsewhere = false;
float4 _haniyaSource(float2 uv) {
    if (any(uv != u.haniyaSomewhere)) _haniyaElsewhere = true;
    return _haniyaColor;
}
#define source _haniyaSource
#define sceneColorSlot() a_table_of_colours_has_no_picture
#define texel() a_table_of_colours_has_no_neighbours
#define passSize() a_table_of_colours_has_no_size
#define effect _haniyaGrade
)";
constexpr const char* gradeBake = R"(
#undef effect
float4 effect(float2 uv) {
    uint2 at = uint2(_haniyaPassPixel);
    float most = float(pc.height - 1u);
    _haniyaColor = float4(float3(float(at.x % pc.height), float(at.y), float(at.x / pc.height)) / most, 1.0);
    float4 graded = _haniyaGrade(u.haniyaSomewhere);
    return float4(saturate(graded.rgb), _haniyaElsewhere ? -1.0 : 1.0);
}
)";
}  // namespace

Result<ShaderSource> bakedTexture(ShaderSource pass) {
    if (pass.mode != ShaderMode::Pass || !pass.outputs.empty()) return wrong(pass, "expected a shader with mode \"pass\" that returns one colour from effect(uv)");
    return passOf(std::move(pass), std::string(still) + noScene, {});
}

Result<ShaderSource> bakedSurface(ShaderSource hooks, const SurfaceStart& start) {
    if (hooks.mode != ShaderMode::Hooks || !hasHook(hooks.hooks, ShaderHook::Surface)) return wrong(hooks, "expected a shader with the \"surface\" hook");
    if (hooks.hooks != ShaderHook::Surface)
        return wrong(hooks, "has other hooks than \"surface\", which images cannot stand for: they move vertices or light the surface while the game runs. "
                            "Put the surface into a shader of its own and give the baked images to the material that keeps the others");
    if (!hooks.attributes.empty()) return wrong(hooks, "reads attributes of a mesh, which a baked image does not have");
    std::string before = std::string(still) + noScene;
    const bool from[] = {start.baseColor, start.normal, start.metallicRoughness, start.occlusion, start.emissive};
    for (std::size_t i = 0; i < std::size(from); ++i)
        if (from[i]) {
            before += "#define _HANIYA_FROM_" + std::to_string(i) + " 1\n";
            hooks.textures.emplace_back(startTextures[i]);
        }
    for (const auto& [has, name] : {std::pair{start.coat, "COAT"}, {start.sheen, "SHEEN"}, {start.anisotropy, "ANISOTROPY"}, {start.iridescence, "IRIDESCENCE"}})
        if (has) before += std::string("#define _HANIYA_") + name + " 1\n";
    if (start.mesh) {
        before += "#define _HANIYA_ON_MESH 1\n";
        for (const char* name : {bake::places, bake::normals, bake::tangents, bake::coordinates}) hooks.textures.emplace_back(name);
    }
    hooks.uniforms.push_back({bake::map, UniformType::Uint});
    hooks.uniforms.push_back({bake::turned, UniformType::Bool});
    hooks.uniforms.push_back({bake::start, UniformType::Mat4});
    hooks.uniforms.push_back({bake::more, UniformType::Mat4});
    return passOf(std::move(hooks), before + surfaceTypes, surfaceBake);
}

Result<ShaderSource> bakedSky(const ShaderSource* hooks, bool panorama, bool sun, bool ambient) {
    ShaderSource source;
    std::string before = still, after = std::string(detail::iblCommon) + cubeBake;
    before += noScene;
    if (hooks) {
        source = *hooks;
        if (source.mode != ShaderMode::Hooks || source.hooks != ShaderHook::Sky) return wrong(source, "expected a shader with the \"sky\" hook and no other");
        before += "struct EnvContext {\n";
        if (ambient) before += "    float3 ambient;\n";
        if (sun) before += "    float3 sunDir;\n    float3 sunColor;\n";
        before += "    uint pad;\n};\n";
        after += "float3 _haniyaSkyAt(float3 dir) {\n    EnvContext env;\n    env.pad = 0u;\n";
        if (ambient) after += "    env.ambient = u.haniyaAmbient;\n";
        if (sun) after += "    env.sunDir = u.haniyaSunDirection;\n    env.sunColor = u.haniyaSunColor;\n";
        after += "    return sky(dir, env);\n}\n";
        if (ambient) source.uniforms.push_back({bake::ambient, UniformType::Vec3});
        if (sun) source.uniforms.push_back({bake::sunDirection, UniformType::Vec3}), source.uniforms.push_back({bake::sunColor, UniformType::Vec3});
    } else if (panorama) {
        source.name = "panorama";
        source.textures = {bake::panorama};
        // The middle of the picture is at -Z, where a camera looks that is not turned.
        after += "float3 _haniyaSkyAt(float3 d) {\n    return sampleLevel_panorama(float2(atan2(d.x, -d.z) / (2.0 * IBL_PI) + 0.5, acos(clamp(d.y, -1.0, 1.0)) / IBL_PI), 0.0).rgb;\n}\n";
    } else {
        source.name = "sky";
        for (const char* name : {"zenith", "horizon", "ground", "sunDirection", "sunColor"}) source.uniforms.push_back({name, UniformType::Vec4});
        after = detail::defaultSkyEval + after +
                "float3 _haniyaSkyAt(float3 dir) {\n    SkyParams p;\n    p.zenith = u.zenith;\n    p.horizon = u.horizon;\n    p.ground = u.ground;\n"
                "    p.sunDir = u.sunDirection;\n    p.sunColor = u.sunColor;\n    return evalDefaultSky(dir, p);\n}\n";
    }
    return passOf(std::move(source), before, after + skyBake);
}

namespace {
ShaderSource lightOf(const char* name, const char* code) {
    ShaderSource source;
    source.name = name;
    source.textures.emplace_back(bake::sky, render::TextureKind::Cube);
    source.uniforms = {{bake::roughness, UniformType::Float}};
    return passOf(std::move(source), {}, std::string(detail::iblCommon) + cubeBake + lightBake + code);
}
}  // namespace
ShaderSource bakedIrradiance() { return lightOf("irradiance", irradianceBake); }
ShaderSource bakedReflections() { return lightOf("reflections", reflectionsBake); }

Result<ShaderSource> bakedGrade(ShaderSource pass) {
    if (pass.mode != ShaderMode::Pass || !pass.outputs.empty()) return wrong(pass, "expected a shader with mode \"pass\" that returns one colour from effect(uv)");
    pass.uniforms.push_back({bake::somewhere, UniformType::Vec2});
    return passOf(std::move(pass), std::string(still) + gradeBefore, gradeBake);
}
}  // namespace haniya::renderer
