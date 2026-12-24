#pragma once
// Built-in Slang graphics shaders for default procedural sky, bloom pyramid, tone mapping (AgX/ACES/Neutral/None),
// and optional 1D/3D strip LUT grading. Baked into BakedShaders.inc so release players stay zero-Slang.

namespace haniya::renderer::detail {

constexpr const char* atmosphereShader = R"(
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(0, 0)]] TextureCube cubeTextures[];
[[vk::binding(1, 0)]] SamplerState samplers[];
[[vk::binding(2, 0)]] ByteAddressBuffer buffers[];

struct AtmConstants {
    float4 v0;  // sky: right.xyz, tanX | bloom: srcTexel.xy, threshold, softKnee | tonemap: exposure, bloomIntensity, lutIntensity, 0
    float4 v1;  // sky: up.xyz, tanY    | bloom: dstTexel.xy, 0, 0                 | tonemap: texelSize.xy, 0, 0
    float4 v2;  // sky: forward.xyz, 0
    uint u0, u1, u2, u3;  // sky: paramsBuf, encode | bloom: srcTex, addTex, sampler, flags | tonemap: sceneTex, bloomTex, lutTex, sampler
    uint u4, u5, u6, u7;  // tonemap: toneMap, Curve, lutSize (0=1D, >=2=3D N; top bit: encoded), lutWidth
};
[[vk::push_constant]] ConstantBuffer<AtmConstants> pc;

struct FsOut {
    float4 position : SV_Position;
    float2 ndc : NDC;
};

[shader("vertex")]
FsOut fsVert(uint id : SV_VertexID) {
    float2 corner = float2((id << 1) & 2, id & 2);
    float2 ndc = corner * 2.0 - 1.0;
    FsOut o;
    o.position = float4(ndc, 1.0, 1.0);
    o.ndc = ndc;
    return o;
}

[shader("fragment")]
float4 defaultSkyFrag(FsOut i) : SV_Target {
    float3 dir = normalize(pc.v2.xyz + pc.v0.xyz * (i.ndc.x * pc.v0.w) + pc.v1.xyz * (i.ndc.y * pc.v1.w));
    SkyParams p = buffers[pc.u0].Load<SkyParams>(0);
    float3 rgb = p.ground.w > 1.5
        ? cubeTextures[NonUniformResourceIndex(asuint(p.sunDir.w))].Sample(samplers[NonUniformResourceIndex(asuint(p.sunColor.w))], dir).rgb * p.horizon.w
        : evalDefaultSky(dir, p);
    if ((pc.u1 & 1u) != 0u)
        rgb = pow(max(rgb, float3(0.0, 0.0, 0.0)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return float4(rgb, 1.0);
}

float3 softThreshold(float3 c, float threshold, float knee) {
    float br = max(c.r, max(c.g, c.b));
    float k = max(threshold * knee, 1e-4);
    float soft = clamp(br - threshold + k, 0.0, 2.0 * k);
    soft = (soft * soft) / (4.0 * k + 1e-5);
    float contrib = max(soft, br - threshold) / max(br, 1e-5);
    return c * max(contrib, 0.0);
}

float3 sampleClamped(uint tex, uint smp, float2 uv) {
    return clamp(textures[NonUniformResourceIndex(tex)].SampleLevel(samplers[NonUniformResourceIndex(smp)], uv, 0.0).rgb,
                 float3(0.0, 0.0, 0.0), float3(65000.0, 65000.0, 65000.0));
}

// 13-tap Jimenez downsample filter.
[shader("fragment")]
float4 bloomDownFrag(FsOut i) : SV_Target {
    float2 uv = i.position.xy * pc.v1.xy;
    float2 t = pc.v0.xy;
    uint tex = pc.u0, smp = pc.u2;
    float3 a = sampleClamped(tex, smp, uv + float2(-2, -2) * t);
    float3 b = sampleClamped(tex, smp, uv + float2( 0, -2) * t);
    float3 c = sampleClamped(tex, smp, uv + float2( 2, -2) * t);
    float3 d = sampleClamped(tex, smp, uv + float2(-1, -1) * t);
    float3 e = sampleClamped(tex, smp, uv + float2( 1, -1) * t);
    float3 f = sampleClamped(tex, smp, uv + float2(-2,  0) * t);
    float3 g = sampleClamped(tex, smp, uv);
    float3 h = sampleClamped(tex, smp, uv + float2( 2,  0) * t);
    float3 j = sampleClamped(tex, smp, uv + float2(-1,  1) * t);
    float3 k = sampleClamped(tex, smp, uv + float2( 1,  1) * t);
    float3 l = sampleClamped(tex, smp, uv + float2(-2,  2) * t);
    float3 m = sampleClamped(tex, smp, uv + float2( 0,  2) * t);
    float3 n = sampleClamped(tex, smp, uv + float2( 2,  2) * t);
    float3 res = g * 0.125 + (a + c + l + n) * 0.03125 + (b + f + h + m) * 0.0625 + (d + e + j + k) * 0.125;
    if ((pc.u3 & 1u) != 0u)
        res = softThreshold(res, pc.v0.z, pc.v0.w);
    return float4(max(res, float3(0.0, 0.0, 0.0)), 1.0);
}

// 9-tap tent upsample combined with current mip level.
[shader("fragment")]
float4 bloomUpFrag(FsOut i) : SV_Target {
    float2 uv = i.position.xy * pc.v1.xy;
    float2 t = pc.v0.xy;
    uint src = pc.u0, add = pc.u1, smp = pc.u2;
    float3 up = sampleClamped(src, smp, uv + float2(-1, -1) * t) * 1.0
              + sampleClamped(src, smp, uv + float2( 0, -1) * t) * 2.0
              + sampleClamped(src, smp, uv + float2( 1, -1) * t) * 1.0
              + sampleClamped(src, smp, uv + float2(-1,  0) * t) * 2.0
              + sampleClamped(src, smp, uv) * 4.0
              + sampleClamped(src, smp, uv + float2( 1,  0) * t) * 2.0
              + sampleClamped(src, smp, uv + float2(-1,  1) * t) * 1.0
              + sampleClamped(src, smp, uv + float2( 0,  1) * t) * 2.0
              + sampleClamped(src, smp, uv + float2( 1,  1) * t) * 1.0;
    float3 base = sampleClamped(add, smp, uv);
    return float4(base + up * (1.0 / 16.0), 1.0);
}

// AgX tone mapper (Troy Sobotka inset/contrast/outset approximation). The fit yields gamma 2.2
// display values, so the 2.2 EOTF brings them back to linear like every other operator here.
float3 tonemapAgX(float3 color) {
    const float3x3 agxMat = float3x3(
        0.842479062253094,  0.0784335999999992, 0.0792237451477643,
        0.0423282422610123, 0.878468636469772,  0.0791661274605434,
        0.0423756549057051, 0.0784336,          0.879142973793104);
    const float3x3 agxMatInv = float3x3(
         1.19687900512017,  -0.0980208811401368, -0.0990297440797205,
        -0.0528968517574562, 1.15190312990417,   -0.0989611768448433,
        -0.0529716355144438,-0.0980434501171241,  1.15107367264116);
    float3 v = mul(agxMat, max(color, float3(0.0, 0.0, 0.0)));
    v = clamp(log2(max(v, float3(1e-10, 1e-10, 1e-10))), -12.47393, 4.026069);
    v = (v + 12.47393) / (4.026069 + 12.47393);
    float3 x2 = v * v;
    float3 x4 = x2 * x2;
    v = + 15.5 * x4 * x2 - 40.14 * x4 * v + 31.96 * x4 - 6.868 * x2 * v + 0.4298 * x2 + 0.1191 * v - 0.00232;
    v = mul(agxMatInv, v);
    return pow(saturate(v), float3(2.2, 2.2, 2.2));
}

float3 tonemapACES(float3 x) {
    x = max(x, float3(0.0, 0.0, 0.0));
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

// Khronos PBR Neutral tone mapper.
float3 tonemapNeutral(float3 color) {
    color = max(color, float3(0.0, 0.0, 0.0));
    float startCompression = 0.8 - 0.04;
    float desaturation = 0.15;
    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) return saturate(color);
    float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return saturate(lerp(color, float3(newPeak, newPeak, newPeak), g));
}

float3 applyLut(float3 c, uint lutTex, uint smp, uint lutSize, uint lutWidth) {
    c = saturate(c);
    if (lutSize == 0u) {
        float w = float(lutWidth);
        float scale = (w - 1.0) / w;
        float off = 0.5 / w;
        float r = textures[NonUniformResourceIndex(lutTex)].SampleLevel(samplers[NonUniformResourceIndex(smp)], float2(c.r * scale + off, 0.5), 0.0).r;
        float g = textures[NonUniformResourceIndex(lutTex)].SampleLevel(samplers[NonUniformResourceIndex(smp)], float2(c.g * scale + off, 0.5), 0.0).g;
        float b = textures[NonUniformResourceIndex(lutTex)].SampleLevel(samplers[NonUniformResourceIndex(smp)], float2(c.b * scale + off, 0.5), 0.0).b;
        return float3(r, g, b);
    }
    float n = float(lutSize);
    float r = c.r * (n - 1.0);
    float g = c.g * (n - 1.0);
    float b = c.b * (n - 1.0);
    float b0 = floor(b);
    float b1 = min(b0 + 1.0, n - 1.0);
    float bf = b - b0;
    float u0 = (b0 * n + r + 0.5) / (n * n);
    float u1 = (b1 * n + r + 0.5) / (n * n);
    float v = (g + 0.5) / n;
    float3 s0 = textures[NonUniformResourceIndex(lutTex)].SampleLevel(samplers[NonUniformResourceIndex(smp)], float2(u0, v), 0.0).rgb;
    float3 s1 = textures[NonUniformResourceIndex(lutTex)].SampleLevel(samplers[NonUniformResourceIndex(smp)], float2(u1, v), 0.0).rgb;
    return lerp(s0, s1, bf);
}

float toSrgb(float v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1.0 / 2.4) - 0.055; }
float fromSrgb(float v) { return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4); }

// Colours as this target shows them; passes after post see the same.
float3 shown(float3 c) { return pc.u5 == 1u ? pow(c, float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2)) : float3(toSrgb(c.r), toSrgb(c.g), toSrgb(c.b)); }
float3 fromShown(float3 c) { return pc.u5 == 1u ? pow(c, float3(2.2, 2.2, 2.2)) : float3(fromSrgb(c.r), fromSrgb(c.g), fromSrgb(c.b)); }

[shader("fragment")]
float4 tonemapFrag(FsOut i) : SV_Target {
    float2 uv = i.position.xy * pc.v1.xy;
    float4 src = textures[NonUniformResourceIndex(pc.u0)].Load(int3(int2(i.position.xy), 0));
    float3 c = max(src.rgb, float3(0.0, 0.0, 0.0));
    if (pc.u1 != 0xffffffffu && pc.v0.y > 0.0)
        c += sampleClamped(pc.u1, pc.u3, uv) * pc.v0.y;
    c *= pc.v0.x;
    if (pc.u4 == 0u) c = tonemapAgX(c);
    else if (pc.u4 == 1u) c = tonemapACES(c);
    else if (pc.u4 == 2u) c = tonemapNeutral(c);
    else c = max(c, float3(0.0, 0.0, 0.0));
    if (pc.u2 != 0xffffffffu && pc.v0.z > 0.0) {
        bool encoded = (pc.u6 >> 31) != 0u;
        float3 graded = encoded ? shown(saturate(c)) : c;
        graded = applyLut(graded, pc.u2, pc.u3, pc.u6 & 0x7fffffffu, pc.u7);
        if (encoded)
            graded = fromShown(graded);
        c = lerp(c, graded, saturate(pc.v0.z));
    }
    if (pc.u5 == 1u || pc.u5 == 2u)
        c = shown(max(c, float3(0.0, 0.0, 0.0)));
    else if (pc.u5 == 3u)
        c = float3(fromSrgb(c.r), fromSrgb(c.g), fromSrgb(c.b));
    return float4(c, src.a);
}
)";

}  // namespace haniya::renderer::detail
