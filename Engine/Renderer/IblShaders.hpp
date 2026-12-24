#pragma once
// Built-in Slang compute shaders for procedural sky, IBL cubemap / irradiance / GGX prefilter / BRDF LUT.
// Baked into BakedShaders.inc so release players stay zero-Slang.

namespace haniya::renderer::detail {

// Shared between defaultSkyFrag (AtmosphereShaders.hpp) and envSkyMain below (A5 deduplication).
constexpr const char* defaultSkyEval = R"(
struct SkyParams {
    float4 zenith;   // rgb, w = sunIntensity
    float4 horizon;  // rgb, w = exposure
    float4 ground;   // rgb, w = mode (0 Gradient, 1 RayleighMie, 2 a cube, which who draws the sky samples)
    float4 sunDir;   // xyz toward sun, w = slot of the cube
    float4 sunColor; // rgb, w = slot of its sampler
};

float3 evalDefaultSky(float3 dir, SkyParams p) {
    float3 d = normalize(dir);
    float3 sDir = normalize(p.sunDir.xyz);
    float y = d.y;
    float3 skyCol;
    if (p.ground.w < 0.5) {
        if (y >= 0.0) {
            skyCol = lerp(p.horizon.rgb, p.zenith.rgb, pow(saturate(y), 0.55));
        } else {
            skyCol = lerp(p.horizon.rgb, p.ground.rgb, pow(saturate(-y), 0.45));
        }
        float sunDot = saturate(dot(d, sDir));
        skyCol += p.sunColor.rgb * (pow(sunDot, 24.0) * 0.25 + smoothstep(0.9985, 0.9996, sunDot) * p.zenith.w);
    } else {
        float up = saturate(y);
        float rayleigh = pow(1.0 - up, 3.0);
        float3 atm = lerp(p.zenith.rgb, p.horizon.rgb, rayleigh);
        float sunCos = dot(d, sDir);
        float g = 0.76;
        float g2 = g * g;
        float mie = (1.0 - g2) / max(4.0 * 3.14159265 * pow(max(1.0 + g2 - 2.0 * g * sunCos, 1e-3), 1.5), 1e-4);
        float horizonGlow = exp(-abs(y) * 5.0) * saturate(sunCos * 0.5 + 0.5);
        float sunDisc = smoothstep(0.9988, 0.9996, sunCos) * p.zenith.w;
        float3 upper = atm + p.sunColor.rgb * (min(mie * 0.04, 1.5) + horizonGlow * 0.22 + sunDisc);
        float3 lower = lerp(p.horizon.rgb * 0.75, p.ground.rgb, pow(saturate(-y), 0.4));
        skyCol = lerp(lower, upper, smoothstep(-0.04, 0.04, y));
    }
    return max(skyCol * p.horizon.w, float3(0.0, 0.0, 0.0));
}
)";

constexpr const char* iblCommon = R"(
static const float IBL_PI = 3.14159265;

float3 cubeDir(uint face, float2 uv) {
    float u = uv.x * 2.0 - 1.0;
    float v = uv.y * 2.0 - 1.0;
    if (face == 0u) return normalize(float3( 1.0, -v, -u));
    if (face == 1u) return normalize(float3(-1.0, -v,  u));
    if (face == 2u) return normalize(float3( u,  1.0,  v));
    if (face == 3u) return normalize(float3( u, -1.0, -v));
    if (face == 4u) return normalize(float3( u, -v,  1.0));
    return normalize(float3(-u, -v, -1.0));
}

float radicalInverseVdC(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

float2 hammersley(uint i, uint n) {
    return float2(float(i) / float(n), radicalInverseVdC(i));
}

float3 importanceSampleGGX(float2 xi, float3 n, float roughness) {
    float a = roughness * roughness;
    float phi = 2.0 * IBL_PI * xi.x;
    float cosTheta = sqrt((1.0 - xi.y) / max(1.0 + (a * a - 1.0) * xi.y, 1e-6));
    float sinTheta = sqrt(max(1.0 - cosTheta * cosTheta, 0.0));
    float3 h = float3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
    float3 up = abs(n.z) < 0.999 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
    float3 tangent = normalize(cross(up, n));
    float3 bitangent = cross(n, tangent);
    return normalize(tangent * h.x + bitangent * h.y + n * h.z);
}

float3 importanceSampleCosine(float2 xi, float3 n) {
    float phi = 2.0 * IBL_PI * xi.x;
    float cosTheta = sqrt(1.0 - xi.y);
    float sinTheta = sqrt(xi.y);
    float3 l = float3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
    float3 up = abs(n.z) < 0.999 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
    float3 tangent = normalize(cross(up, n));
    float3 bitangent = cross(n, tangent);
    return normalize(tangent * l.x + bitangent * l.y + n * l.z);
}

float geometrySchlickIbl(float ndv, float roughness) {
    float k = (roughness * roughness) * 0.5;
    return ndv / max(ndv * (1.0 - k) + k, 1e-5);
}

float geometrySmithIbl(float ndv, float ndl, float roughness) {
    return geometrySchlickIbl(ndv, roughness) * geometrySchlickIbl(ndl, roughness);
}
)";

constexpr const char* iblShader = R"(
[[vk::binding(0, 0)]] TextureCube cubeTextures[];
[[vk::binding(1, 0)]] SamplerState samplers[];
[[vk::binding(2, 0)]] ByteAddressBuffer buffers[];
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> storageImages[];

struct IblConstants {
    uint dst0, dst1, dst2, dst3, dst4, dst5;
    uint src;       // params buffer (envSkyMain) or env cubemap (irradiance/prefilter)
    uint sampler;
    uint size;
    float roughness;
    uint envSize;     // edge of the environment cube that src names
    uint sunIsLight;  // envSkyMain: a directional light already stands for the sun's disc
};
[[vk::push_constant]] ConstantBuffer<IblConstants> pc;

// The mip whose texels cover one of `samples` importance samples, so that few samples see all of
// the sky: small bright sources blur instead of being hit by some texels and missed by others.
float sampleLod(float pdf, uint samples) {
    float texel = 4.0 * IBL_PI / (6.0 * float(pc.envSize) * float(pc.envSize));
    return max(0.5 * log2(1.0 / (float(samples) * max(pdf, 1e-6) * texel)) + 1.0, 0.0);
}

float3 envAt(float3 dir, float lod) {
    return cubeTextures[NonUniformResourceIndex(pc.src)].SampleLevel(samplers[NonUniformResourceIndex(pc.sampler)], dir, lod).rgb;
}

uint faceSlot(uint face) {
    if (face == 0u) return pc.dst0;
    if (face == 1u) return pc.dst1;
    if (face == 2u) return pc.dst2;
    if (face == 3u) return pc.dst3;
    if (face == 4u) return pc.dst4;
    return pc.dst5;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void envSkyMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= pc.size || id.y >= pc.size || id.z >= 6u) return;
    float2 uv = (float2(id.xy) + 0.5) / float(pc.size);
    float3 dir = cubeDir(id.z, uv);
    SkyParams p = buffers[pc.src].Load<SkyParams>(0);
    if (pc.sunIsLight != 0u)
        p.zenith.w = 0.0;
    float3 c;
    if (p.ground.w > 1.5) {
        uint cube = asuint(p.sunDir.w), width, height;
        cubeTextures[NonUniformResourceIndex(cube)].GetDimensions(width, height);
        float lod = max(log2(float(width) / float(pc.size)), 0.0);
        c = cubeTextures[NonUniformResourceIndex(cube)].SampleLevel(samplers[NonUniformResourceIndex(asuint(p.sunColor.w))], dir, lod).rgb * p.horizon.w;
    } else {
        c = evalDefaultSky(dir, p);
    }
    c = min(c, float3(65000.0, 65000.0, 65000.0));
    storageImages[NonUniformResourceIndex(faceSlot(id.z))][id.xy] = float4(c, 1.0);
}

// One face of one environment mip: the mean of the four texels above it (src is their storage slot).
[shader("compute")]
[numthreads(8, 8, 1)]
void envMipMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= pc.size || id.y >= pc.size) return;
    uint2 at = id.xy * 2u;
    float3 sum = storageImages[pc.src][at].rgb + storageImages[pc.src][at + uint2(1u, 0u)].rgb +
                 storageImages[pc.src][at + uint2(0u, 1u)].rgb + storageImages[pc.src][at + uint2(1u, 1u)].rgb;
    storageImages[pc.dst0][id.xy] = float4(sum * 0.25, 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void irradianceMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= pc.size || id.y >= pc.size || id.z >= 6u) return;
    float2 uv = (float2(id.xy) + 0.5) / float(pc.size);
    float3 n = cubeDir(id.z, uv);
    float3 sum = float3(0.0, 0.0, 0.0);
    const uint samples = 128u;
    for (uint i = 0u; i < samples; ++i) {
        float3 l = importanceSampleCosine(hammersley(i, samples), n);
        sum += envAt(l, sampleLod(dot(n, l) / IBL_PI, samples));
    }
    float3 irr = min(sum / float(samples), float3(65000.0, 65000.0, 65000.0));
    storageImages[NonUniformResourceIndex(faceSlot(id.z))][id.xy] = float4(irr, 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void prefilterMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= pc.size || id.y >= pc.size || id.z >= 6u) return;
    float2 uv = (float2(id.xy) + 0.5) / float(pc.size);
    float3 n = cubeDir(id.z, uv);
    if (pc.roughness < 0.001) {
        float3 c = envAt(n, max(log2(float(pc.envSize) / float(pc.size)), 0.0));
        storageImages[NonUniformResourceIndex(faceSlot(id.z))][id.xy] = float4(min(c, float3(65000.0, 65000.0, 65000.0)), 1.0);
        return;
    }
    float3 r = n;
    float3 v = r;
    float3 prefiltered = float3(0.0, 0.0, 0.0);
    float totalWeight = 0.0;
    float a2 = pc.roughness * pc.roughness * pc.roughness * pc.roughness;
    const uint samples = 64u;
    for (uint i = 0u; i < samples; ++i) {
        float3 h = importanceSampleGGX(hammersley(i, samples), n, pc.roughness);
        float3 l = normalize(2.0 * dot(v, h) * h - v);
        float ndl = max(dot(n, l), 0.0);
        if (ndl > 0.0) {
            // With v = n the reflected direction's density is D(h) / 4.
            float ndh = saturate(dot(n, h));
            float d = ndh * ndh * (a2 - 1.0) + 1.0;
            prefiltered += envAt(l, sampleLod(a2 / (4.0 * IBL_PI * d * d), samples)) * ndl;
            totalWeight += ndl;
        }
    }
    float3 outCol = totalWeight > 0.0 ? prefiltered / totalWeight : float3(0.0, 0.0, 0.0);
    storageImages[NonUniformResourceIndex(faceSlot(id.z))][id.xy] = float4(min(outCol, float3(65000.0, 65000.0, 65000.0)), 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void brdfLutMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= pc.size || id.y >= pc.size) return;
    float ndv = max((float(id.x) + 0.5) / float(pc.size), 1e-4);
    float roughness = max((float(id.y) + 0.5) / float(pc.size), 1e-4);
    float3 v = float3(sqrt(max(1.0 - ndv * ndv, 0.0)), 0.0, ndv);
    float3 n = float3(0.0, 0.0, 1.0);
    float a = 0.0, b = 0.0;
    const uint samples = 128u;
    for (uint i = 0u; i < samples; ++i) {
        float3 h = importanceSampleGGX(hammersley(i, samples), n, roughness);
        float3 l = normalize(2.0 * dot(v, h) * h - v);
        float ndl = max(l.z, 0.0);
        float ndh = max(h.z, 0.0);
        float vdh = max(dot(v, h), 0.0);
        if (ndl > 0.0) {
            float g = geometrySmithIbl(ndv, ndl, roughness);
            float gVis = (g * vdh) / max(ndh * ndv, 1e-5);
            float fc = pow(1.0 - vdh, 5.0);
            a += (1.0 - fc) * gVis;
            b += fc * gVis;
        }
    }
    storageImages[NonUniformResourceIndex(pc.dst0)][id.xy] = float4(a / float(samples), b / float(samples), 0.0, 1.0);
}
)";

constexpr const char* customSkyCubePrelude = R"(
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(1, 0)]] SamplerState samplers[];
[[vk::binding(2, 0)]] ByteAddressBuffer buffers[];
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> storageImages[];

struct SkyCubeConstants {
    float4 eye;
    uint dst0, dst1, dst2, dst3, dst4, dst5;
    uint size, frame;
};
[[vk::push_constant]] ConstantBuffer<SkyCubeConstants> pc;

struct FrameHeader {
    float4 ambient;
    uint lightCount, shadowLight, cascades, shadowSize;
    uint directionalCount, pad0, pad1, pad2;
};
void _haniyaLookBack(inout float time, inout uint tick, inout float3 eye) {}
)";

constexpr const char* customSkyCubeEntry = R"(
uint _haniyaCubeFaceSlot(uint face) {
    if (face == 0u) return pc.dst0;
    if (face == 1u) return pc.dst1;
    if (face == 2u) return pc.dst2;
    if (face == 3u) return pc.dst3;
    if (face == 4u) return pc.dst4;
    return pc.dst5;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void envCustomSkyMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= pc.size || id.y >= pc.size || id.z >= 6u) return;
    float2 uv = (float2(id.xy) + 0.5) / float(pc.size);
    float3 dir = cubeDir(id.z, uv);
    EnvContext env = makeEnvContext();
    _haniyaSky::_haniyaBind();
    float3 rgb = clamp(_haniyaSky::sky(dir, env), float3(0.0, 0.0, 0.0), float3(65000.0, 65000.0, 65000.0));
    storageImages[NonUniformResourceIndex(_haniyaCubeFaceSlot(id.z))][id.xy] = float4(rgb, 1.0);
}
)";

}  // namespace haniya::renderer::detail
