#pragma once
// Slang lighting shared by every material module, after `prelude`: light falloff, cascaded shadows,
// the BRDF and image based light.

namespace haniya::renderer::detail {
constexpr const char* lighting = R"(
static const float PI = 3.14159265;

float3 lightRadiance(LightData l, float3 position, out float3 direction) {
    float kind = l.vector.w;
    if (kind < 0.5) {
        direction = -normalize(l.vector.xyz);
        return l.color.rgb;
    }
    float3 d = l.vector.xyz - position;
    float distance = length(d);
    direction = d / max(distance, 1e-4);
    float fade = saturate(1.0 - distance / max(l.color.w, 1e-4));
    fade *= fade;
    if (kind > 1.5)
        fade *= smoothstep(l.spot.w, max(l.extra.x, l.spot.w + 1e-3), dot(-direction, normalize(l.spot.xyz)));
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
    if (pc.hasShadowMap == 0)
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
};

float _haniyaSchlick(float x) { return pow(1.0 - x, 5.0); }

_HaniyaBrdf _haniyaBrdf(Surface s) {
    _HaniyaBrdf b;
    b.n = normalize(s.normal);
    b.v = normalize(pc.eye.xyz - s.position);
    float metallic = saturate(s.metallic);
    b.alpha = max(s.roughness * s.roughness, 0.002);
    b.f0 = lerp(s.f0, s.albedo.rgb, metallic);
    b.f90 = lerp(s.f90, 1.0, metallic);
    b.diffuse = s.albedo.rgb * (1.0 - metallic);
    b.nv = max(dot(b.n, b.v), 1e-4);
    b.coat = s.clearcoat;
    b.coatAlpha = max(s.clearcoatRoughness * s.clearcoatRoughness, 0.002);
    b.coatN = s.clearcoatNormal;
    b.coatNv = max(dot(b.coatN, b.v), 1e-4);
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

// Light reflected towards the eye per unit of radiance from direction l, with nl = dot(n, l) > 0.
float3 _haniyaReflected(_HaniyaBrdf b, float3 l, float nl) {
    float3 h = normalize(l + b.v);
    float grazing = _haniyaSchlick(saturate(dot(b.v, h)));
    float3 fresnel = b.f0 + (b.f90 - b.f0) * grazing;
    float3 specular = _haniyaGgx(saturate(dot(b.n, h)), nl, b.nv, b.alpha) * fresnel * PI;
    float3 sum = (b.diffuse * (1.0 - fresnel) + specular) * nl;
    if (b.coat > 0.0) {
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
    if (any(e.iblSlots.xyz == 0xffffffffu))
        return ambient * (b.diffuse + b.f0) * s.occlusion;
    float3 fRough = b.f0 + (max(float3(1.0 - s.roughness, 1.0 - s.roughness, 1.0 - s.roughness) * b.f90, b.f0) - b.f0) * _haniyaSchlick(b.nv);
    float3 irradiance = cubeTextures[NonUniformResourceIndex(e.iblSlots.x)].SampleLevel(
        samplers[NonUniformResourceIndex(e.iblSlots.w)], b.n, 0.0).rgb;
    float2 brdf = textures[NonUniformResourceIndex(e.iblSlots.z)].SampleLevel(
        samplers[NonUniformResourceIndex(e.iblSlots.w)], float2(b.nv, saturate(s.roughness)), 0.0).rg;
    float3 sum = (1.0 - fRough) * b.diffuse * irradiance +
                 _haniyaPrefiltered(e, reflect(-b.v, b.n), s.roughness) * (b.f0 * brdf.x + b.f90 * brdf.y);
    if (b.coat > 0.0) {
        float share = b.coat * (0.04 + 0.96 * _haniyaSchlick(b.coatNv));
        sum = sum * (1.0 - share) + share * _haniyaPrefiltered(e, reflect(-b.v, b.coatN), s.clearcoatRoughness);
    }
    return sum * e.iblFog0.x * s.occlusion;
}

// Adds the lights of the scene to `sum`.
float3 _haniyaDirect(Surface s, _HaniyaBrdf b, FrameHeader header, float3 sum) {
    // Directional lights, then the point and spot lights of this pixel's cluster (or all of them).
    uint localFirst = header.directionalCount, localCount = header.lightCount - header.directionalCount;
    uint listAt = 0xffffffffu;
    if (pc.views != 0xffffffffu) {
        ViewData view = buffers[pc.views].Load<ViewData>(pc.view * 112);
        float2 rel = (s.pixel - view.viewport.xy) / view.viewport.zw;
        uint tx = min(uint(max(rel.x, 0.0) * float(clusterX)), clusterX - 1);
        uint ty = min(uint(max(rel.y, 0.0) * float(clusterY)), clusterY - 1);
        uint tz = sliceOf(view, -dot(view.row2, float4(s.position, 1.0)));
        uint at = 4 + (view.base + (tz * clusterY + ty) * clusterX + tx) * clusterLights * 4;
        uint count = buffers[pc.clusters].Load(at);
        if (count < clusterLights) {
            listAt = at;
            localCount = count;
        }
    }
    for (uint k = 0; k < header.directionalCount + localCount; ++k) {
        uint i = k < header.directionalCount ? k
               : listAt == 0xffffffffu ? localFirst + (k - header.directionalCount)
               : buffers[pc.clusters].Load(listAt + 4 + (k - header.directionalCount) * 4);
        LightData light = buffers[pc.frame].Load<LightData>(lightsOffset + i * 64);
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

float3 standardLighting(Surface s) {
    FrameHeader header = buffers[pc.frame].Load<FrameHeader>(0);
    _HaniyaBrdf b = _haniyaBrdf(s);
    return _haniyaDirect(s, b, header, _haniyaSurroundings(b, s, header.ambient.rgb));
}

// What the surface emits, dimmed by a clear coat over it.
float3 _haniyaEmitted(Surface s) {
    if (s.clearcoat <= 0.0)
        return s.emissive;
    float nv = max(dot(s.clearcoatNormal, normalize(pc.eye.xyz - s.position)), 1e-4);
    return s.emissive * (1.0 - s.clearcoat * (0.04 + 0.96 * _haniyaSchlick(nv)));
}

float4 standard(Surface s) {
    if (s.unlit)
        return float4(s.albedo.rgb + s.emissive, s.albedo.a);
    return float4(standardLighting(s) + _haniyaEmitted(s), s.albedo.a);
}
)";
}  // namespace haniya::renderer::detail
