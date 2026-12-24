#pragma once
// Slang lighting shared by every material module, after `prelude`: light falloff, cascaded shadows,
// the BRDF and image based light.

namespace haniya::renderer::detail {
constexpr const char* lighting = R"(
struct LightSample {
    float3 direction;  // towards the light
    float3 radiance;
    float shadow;
    uint kind;         // 0 directional, 1 point, 2 spot
};

float3 lightRadiance(LightData l, float3 position, out float3 direction) {
    float kind = l.vector.w;
    if (kind < 0.5) {
        direction = -normalize(l.vector.xyz);
        return l.color.rgb;
    }
    float3 d = l.vector.xyz - position;
    float distance = length(d);
    direction = d / max(distance, 1e-4);
    float part = distance / max(l.color.w, 1e-4), fade = saturate(1.0 - part);
    fade *= fade;
    if (l.natural > 0.0) {
        float end = saturate(1.0 - part * part * part * part);
        fade = end * end / max(distance * distance, 1e-4);
    }
    if (kind > 1.5)
        fade *= smoothstep(l.spot.w, max(l.inner, l.spot.w + 1e-3), dot(-direction, normalize(l.spot.xyz)));
    return l.color.rgb * fade;
}

// Fraction of light reaching atlas texel position `at` of one cascade: a box three texels wide,
// weighted by the part of each texel it covers, so the result moves smoothly with the position.
float cascadeLight(float2 at, float depth, float bias) {
    float2 corner = at - 0.5;
    int2 base = int2(floor(corner));
    float2 part = corner - float2(base);
    float lit = 0.0;
    // The atlas descriptor is constant across the draw. Only texel coordinates vary.
    [unroll] for (int dy = -1; dy <= 2; ++dy)
        [unroll] for (int dx = -1; dx <= 2; ++dx) {
            float wx = dx == -1 ? 1.0 - part.x : dx == 2 ? part.x : 1.0;
            float wy = dy == -1 ? 1.0 - part.y : dy == 2 ? part.y : 1.0;
            float stored = textures[pc.shadowMap].Load(int3(base + int2(dx, dy), 0)).r;
            lit += depth <= stored + bias ? wx * wy : 0.0;
        }
    return lit / 9.0;
}

// Fraction of the shadow light reaching a point, from the first cascade that holds it, sampled a
// texel along the normal to avoid acne. The outer tenth of a cascade blends into the next one, and
// of the last into full light: 1 outside every cascade.
float shadowFactor(FrameHeader header, float3 position, float3 normal) {
    if ((pc.hasShadowMap & 1u) == 0u)
        return 1.0;
    float size = float(header.shadowSize);
    float limit = 1.0 - max(0.03, 6.0 / size);  // keeps the filter inside its part of the atlas
    float lit = 0.0, left = 1.0;
    for (uint c = 0; c < header.cascades; ++c) {
        CascadeData cd = buffers[pc.frame].Load<CascadeData>(lightsOffset + header.lightCount * 64 + c * 80);
        float4 p = float4(position + normal * cd.info.x * cd.info.z, 1.0);
        float3 clip = float3(dot(cd.row0, p), dot(cd.row1, p), dot(cd.row2, p));
        float edge = max(abs(clip.x), abs(clip.y));
        if (edge > limit || clip.z < 0.0 || clip.z > 1.0)
            continue;
        float2 at = float2((clip.x * 0.5 + 0.5 + float(c)) * size, (0.5 - clip.y * 0.5) * size);
        float share = left * saturate((limit - edge) * 10.0);
        lit += share * cascadeLight(at, clip.z, cd.info.w);
        left -= share;
        if (left < 0.004)
            break;
    }
    return lit + left;
}

// Metallic-roughness BRDF: Lambert diffuse and GGX specular with Smith visibility and Schlick
// Fresnel, under an optional clear coat. Light colour is radiance at the surface, so diffuse needs
// no 1/pi.
struct _HaniyaBrdf {
    float3 n, v, diffuse, f0;
    float f90, alpha, nv;
    float coat, coatAlpha, coatNv;
    float3 coatN;
    float3 sheen;
    float sheenAlpha, sheenAll;  // what the sheen takes from the light for the rest is sheenAll times its brightest colour
    float stretched, along;      // how far highlights are stretched, and their roughness that way
    float3 t, bt;
    float film;
    float3 filmed, filmF0;       // reflection of the thin film as seen from here, and what it would be facing the surface
};

float _haniyaSchlick(float x) { return pow(1.0 - x, 5.0); }

_HaniyaBrdf _haniyaBrdf(Surface s) {
    _HaniyaBrdf b;
    b.n = normalize(s.normal);
    b.v = _haniyaToEye(s.position);
    float metallic = saturate(s.metallic);
    b.alpha = max(s.roughness * s.roughness, 0.002);
    b.f0 = lerp(s.f0, s.albedo.rgb, metallic);
    b.f90 = lerp(s.f90, 1.0, metallic);
    b.diffuse = s.albedo.rgb * (1.0 - metallic);
    b.nv = max(dot(b.n, b.v), 1e-4);
    b.coat = _haniyaExtends() ? s.clearcoat : 0.0;
    b.coatAlpha = max(s.clearcoatRoughness * s.clearcoatRoughness, 0.002);
    b.coatN = s.clearcoatNormal;
    b.coatNv = max(dot(b.coatN, b.v), 1e-4);
    b.sheen = s.sheen;
    b.sheenAlpha = b.sheenAll = 0.0;
    if (_haniyaLayers() && any(s.sheen > 0.0)) {
        float roughness = max(s.sheenRoughness, 0.07);
        b.sheenAlpha = roughness * roughness;
        b.sheenAll = _haniyaSheenAll(b.nv, roughness);
    }
    b.stretched = _haniyaLayers() && dot(s.anisotropyDirection, s.anisotropyDirection) > 0.0 ? saturate(s.anisotropy) : 0.0;
    b.along = b.alpha;
    b.t = b.bt = float3(0.0, 0.0, 0.0);
    if (_haniyaLayers() && b.stretched > 0.0) {
        b.along = lerp(b.alpha, 1.0, b.stretched * b.stretched);
        b.bt = normalize(cross(b.n, s.anisotropyDirection));
        b.t = cross(b.bt, b.n);
    }
    b.film = _haniyaLayers() ? saturate(s.iridescence) : 0.0;
    b.filmed = b.filmF0 = b.f0;
    if (_haniyaLayers() && b.film > 0.0) {
        b.filmed = _haniyaFilm(b.f0, s.iridescenceIor, s.iridescenceThickness, saturate(b.nv));
        float grazing = min(_haniyaSchlick(saturate(b.nv)), 0.9999);
        b.filmF0 = saturate((b.filmed - b.f90 * grazing) / (1.0 - grazing));
    }
    return b;
}

// Distribution times visibility.
float _haniyaGgx(float nh, float nl, float nv, float alpha) {
    float a2 = alpha * alpha;
    float denominator = nh * nh * (a2 - 1.0) + 1.0;
    float distribution = a2 / (PI * denominator * denominator);
    float k = alpha * 0.5;
    return distribution * (0.25 / ((nl * (1.0 - k) + k) * (nv * (1.0 - k) + k)));
}

// What is left of the light for the surface below the sheen.
float _haniyaUnderSheen(_HaniyaBrdf b) { return 1.0 - saturate(max(b.sheen.x, max(b.sheen.y, b.sheen.z)) * b.sheenAll); }

// Light reflected towards the eye per unit of radiance from direction l, with nl = dot(n, l) > 0.
float3 _haniyaReflected(_HaniyaBrdf b, float3 l, float nl) {
    float3 h = normalize(l + b.v);
    float grazing = _haniyaSchlick(saturate(dot(b.v, h)));
    float3 fresnel = b.f0 + (b.f90 - b.f0) * grazing;
    if (_haniyaLayers() && b.film > 0.0)
        fresnel = lerp(fresnel, b.filmed, b.film);
    float nh = saturate(dot(b.n, h));
    float shine = _haniyaLayers() && b.stretched > 0.0 ? _haniyaStretched(h, l, b.v, nh, nl, b.nv, b.t, b.bt, b.along, b.alpha) : _haniyaGgx(nh, nl, b.nv, b.alpha);
    float3 sum = (b.diffuse * (1.0 - saturate(fresnel)) + shine * fresnel * PI) * nl;
    if (_haniyaLayers() && b.sheenAlpha > 0.0)
        sum = sum * _haniyaUnderSheen(b) + b.sheen * (_haniyaSheen(nh, nl, b.nv, b.sheenAlpha) * PI * nl);
    if (_haniyaExtends() && b.coat > 0.0) {
        float share = b.coat * (0.04 + 0.96 * grazing);
        float coatNl = max(dot(b.coatN, l), 0.0);
        sum = sum * (1.0 - share) + share * _haniyaGgx(saturate(dot(b.coatN, h)), coatNl, b.coatNv, b.coatAlpha) * PI * coatNl;
    }
    return sum;
}

float3 _haniyaPrefiltered(EnvGpu e, float3 direction, float roughness) {
    return cubeTextures[NonUniformResourceIndex(e.iblSlots.y)].SampleLevel(
        samplers[NonUniformResourceIndex(e.iblSlots.w)], direction, saturate(roughness) * e.iblFog0.y).rgb;
}

// Light from the surroundings: image based when enabled, else the uniform ambient.
float3 _haniyaSurroundings(_HaniyaBrdf b, Surface s, float3 ambient) {
    EnvGpu e = _haniyaLoadEnv();
    float3 f0 = _haniyaLayers() && b.film > 0.0 ? lerp(b.f0, b.filmF0, b.film) : b.f0;
    if (any(e.iblSlots.xyz == 0xffffffffu))
        return ambient * (_haniyaLayers() ? (b.diffuse + f0) * _haniyaUnderSheen(b) + b.sheen * b.sheenAll : b.diffuse + f0) * s.occlusion;
    float3 fRough = f0 + (max(float3(1.0 - s.roughness, 1.0 - s.roughness, 1.0 - s.roughness) * b.f90, f0) - f0) * _haniyaSchlick(b.nv);
    float3 irradiance = cubeTextures[NonUniformResourceIndex(e.iblSlots.x)].SampleLevel(
        samplers[NonUniformResourceIndex(e.iblSlots.w)], b.n, 0.0).rgb;
    float2 brdf = textures[NonUniformResourceIndex(e.iblSlots.z)].SampleLevel(
        samplers[NonUniformResourceIndex(e.iblSlots.w)], float2(b.nv, saturate(s.roughness)), 0.0).rg;
    float3 mirror = b.n;
    if (_haniyaLayers() && b.stretched > 0.0) {  // Leans towards the eye along the direction, which draws the surroundings out that way.
        float keep = 1.0 - b.stretched * (1.0 - s.roughness);
        keep *= keep;
        mirror = normalize(lerp(normalize(b.v - b.bt * dot(b.bt, b.v)), b.n, keep * keep));
    }
    float3 sum = (1.0 - fRough) * b.diffuse * irradiance +
                 _haniyaPrefiltered(e, reflect(-b.v, mirror), s.roughness) * (f0 * brdf.x + b.f90 * brdf.y);
    if (_haniyaLayers() && b.sheenAlpha > 0.0)
        sum = sum * _haniyaUnderSheen(b) + b.sheen * b.sheenAll * _haniyaPrefiltered(e, reflect(-b.v, b.n), max(s.sheenRoughness, 0.5));
    if (_haniyaExtends() && b.coat > 0.0) {
        float share = b.coat * (0.04 + 0.96 * _haniyaSchlick(b.coatNv));
        sum = sum * (1.0 - share) + share * _haniyaPrefiltered(e, reflect(-b.v, b.coatN), s.clearcoatRoughness);
    }
    return sum * e.iblFog0.x * s.occlusion;
}

// Directional lights, then the point and spot lights of this pixel's cluster (or all of them).
struct _HaniyaLights { uint directional, count, listAt; };

_HaniyaLights _haniyaLightsOf(Surface s, FrameHeader header) {
    _HaniyaLights lights;
    lights.directional = header.directionalCount;
    lights.count = header.lightCount;
    lights.listAt = 0xffffffffu;
    if (pc.views != 0xffffffffu) {
        ViewData view = buffers[pc.views].Load<ViewData>(pc.view * 112);
        if (view.lens.x == 0.0)
            return lights;
        float2 rel = (s.pixel - view.viewport.xy) / view.viewport.zw;
        uint tx = min(uint(max(rel.x, 0.0) * float(clusterX)), clusterX - 1);
        uint ty = min(uint(max(rel.y, 0.0) * float(clusterY)), clusterY - 1);
        uint tz = sliceOf(view, -dot(view.row2, float4(s.position, 1.0)));
        uint at = 4 + (view.base + (tz * clusterY + ty) * clusterX + tx) * clusterLights * 4;
        uint count = buffers[pc.clusters].Load(at);
        if (count < clusterLights) {
            lights.listAt = at;
            lights.count = header.directionalCount + count;
        }
    }
    return lights;
}

uint _haniyaLightIndex(_HaniyaLights lights, uint k) {
    return k < lights.directional || lights.listAt == 0xffffffffu ? k : buffers[pc.clusters].Load(lights.listAt + 4 + (k - lights.directional) * 4);
}

// The kind of a light that does not reach the layers of a surface.
static const uint _haniyaElsewhere = 0xffffffffu;

LightSample _haniyaLight(FrameHeader header, uint index, Surface s, float3 normal) {
    LightData light = buffers[pc.frame].Load<LightData>(lightsOffset + index * 64);
    LightSample l = (LightSample)0;
    if ((light.layers & s.layers) == 0u) {
        l.direction = normal;
        l.kind = _haniyaElsewhere;
        return l;
    }
    l.radiance = lightRadiance(light, s.position, l.direction);
    l.shadow = index == header.shadowLight ? shadowFactor(header, s.position, normal) : 1.0;
    l.kind = uint(light.vector.w + 0.5);
    return l;
}

// The lights that may reach a surface, for lighting it by hand: for (uint i = 0; i < lightCount(s); ++i) lightAt(s, i).
// One that does not reach the layers of the surface has no radiance.
uint lightCount(Surface s) { return _haniyaLightsOf(s, buffers[pc.frame].Load<FrameHeader>(0)).count; }
LightSample lightAt(Surface s, uint i) {
    FrameHeader header = buffers[pc.frame].Load<FrameHeader>(0);
    return _haniyaLight(header, _haniyaLightIndex(_haniyaLightsOf(s, header), i), s, normalize(s.normal));
}

// Adds the lights of the scene to `sum`.
float3 _haniyaDirect(Surface s, _HaniyaBrdf b, FrameHeader header, float3 sum) {
    _HaniyaLights lights = _haniyaLightsOf(s, header);
    for (uint k = 0; k < lights.count; ++k) {
        uint i = _haniyaLightIndex(lights, k);
        LightData light = buffers[pc.frame].Load<LightData>(lightsOffset + i * 64);
        if ((light.layers & s.layers) == 0u)
            continue;
        float3 l;
        float3 radiance = lightRadiance(light, s.position, l);
        float nl = dot(b.n, l);
        if (nl <= 0.0)
            continue;
        if (i == header.shadowLight)
            radiance *= shadowFactor(header, s.position, b.n);
        sum += _haniyaReflected(b, l, nl) * radiance;
    }
    return sum;
}

// All light of the scene on the surface: every lamp with its shadow, and the surroundings. Without what the surface emits.
float3 standardLighting(Surface s) {
    FrameHeader header = buffers[pc.frame].Load<FrameHeader>(0);
    _HaniyaBrdf b = _haniyaBrdf(s);
    return _haniyaDirect(s, b, header, _haniyaSurroundings(b, s, header.ambient.rgb));
}

// What the engine makes of one light, and of the light from all around.
float3 standardLight(Surface s, LightSample l) {
    _HaniyaBrdf b = _haniyaBrdf(s);
    float nl = dot(b.n, l.direction);
    return nl <= 0.0 ? float3(0.0, 0.0, 0.0) : _haniyaReflected(b, l.direction, nl) * (l.radiance * l.shadow);
}
float3 standardAmbient(Surface s) {
    return _haniyaSurroundings(_haniyaBrdf(s), s, buffers[pc.frame].Load<FrameHeader>(0).ambient.rgb);
}

// The surroundings seen in a direction, blurred by the roughness; the uniform ambient light without IBL.
float3 sampleEnvironment(float3 dir, float roughness) {
    EnvGpu e = _haniyaLoadEnv();
    if (e.iblSlots.y == 0xffffffffu)
        return buffers[pc.frame].Load<FrameHeader>(0).ambient.rgb;
    return _haniyaPrefiltered(e, normalize(dir), roughness) * e.iblFog0.x;
}

// What a white surface facing `dir` receives from all around.
float3 sampleIrradiance(float3 dir) {
    EnvGpu e = _haniyaLoadEnv();
    if (e.iblSlots.x == 0xffffffffu)
        return buffers[pc.frame].Load<FrameHeader>(0).ambient.rgb;
    return cubeTextures[NonUniformResourceIndex(e.iblSlots.x)].SampleLevel(
        samplers[NonUniformResourceIndex(e.iblSlots.w)], normalize(dir), 0.0).rgb * e.iblFog0.x;
}

// The formula of atmosphere.fog, whether or not a shader replaces it for materials.
float3 applyFog(float3 color, float3 position) { return _haniyaApplyBuiltinFog(color, length(pc.eye.xyz - position), position); }

// A surface to light, with the usual values for everything not named.
Surface surfaceAt(float3 position, float3 normal, float3 albedo, float metallic, float roughness) {
    Surface s = (Surface)0;
    s.position = position;
    s.normal = s.clearcoatNormal = normalize(normal);
    s.albedo = float4(albedo, 1.0);
    s.metallic = metallic;
    s.roughness = roughness;
    s.occlusion = 1.0;
    s.f0 = float3(0.04, 0.04, 0.04);
    s.f90 = 1.0;
    s.layers = 0xffffffffu;
    s.sheenRoughness = 0.5;
    s.iridescenceIor = 1.3;
    s.iridescenceThickness = 400.0;
    if (pc.views != 0xffffffffu) {
        float4 viewport = buffers[pc.views].Load<ViewData>(pc.view * 112).viewport, w = float4(position, 1.0);
        s.pixel = viewport.xy + (float2(dot(pc.viewRow0, w), dot(pc.viewRow1, w)) / dot(pc.viewRow3, w) * float2(0.5, -0.5) + 0.5) * viewport.zw;
    }
    return s;
}

// What the surface emits, dimmed by a clear coat over it.
float3 _haniyaEmitted(Surface s) {
    if (!_haniyaExtends() || s.clearcoat <= 0.0)
        return s.emissive;
    float nv = max(dot(s.clearcoatNormal, _haniyaToEye(s.position)), 1e-4);
    return s.emissive * (1.0 - s.clearcoat * (0.04 + 0.96 * _haniyaSchlick(nv)));
}

float4 standard(Surface s) {
    if (s.unlit)
        return float4(s.albedo.rgb + s.emissive, s.albedo.a);
    return float4(standardLighting(s) + _haniyaEmitted(s), s.albedo.a);
}
)";
}  // namespace haniya::renderer::detail
