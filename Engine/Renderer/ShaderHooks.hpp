#pragma once
// M2-B dual-layer Slang hook types, wrappers, and standalone sky shader template.
// Kept separate from Shaders.hpp (A1) so standard baked shaders stay compact.

namespace haniya::renderer::detail {

constexpr const char* hookPrelude = R"(
struct VertexInput {
    float3 position;
    float3 normal;
    float2 uv;
    float4 color;
    uint vertexId;
    uint instanceId;
};
struct DrawContext {
    float time;
    uint tick;
    uint material;
    uint instance;
    float4x4 model;
    float3 eye;
    float2 viewport;
    float4 instanceParams;
};
struct SurfaceContext {
    float time;
    uint tick;
    uint material;
    float3 eye;
    float2 viewport;
    bool frontFace;
    float3 viewDir;
};
struct LightSample {
    float3 direction;
    float3 radiance;
    float shadow;
    uint kind;
};
struct LightContext {
    float3 viewDir;
    float3 eye;
    float time;
    uint tick;
    float2 viewport;
    float3 ambient;
};

uint materialOf(uint instance) { return buffers[pc.visible].Load(instance * 16 + 8); }
uint pickOf(uint instance) { return buffers[pc.visible].Load(instance * 16 + 4); }

// Prefiltered IBL cubemap lookup when enabled, falling back to uniform ambient.
float3 sampleEnvironment(float3 dir, float roughness, EnvContext ctx) {
    EnvGpu e = _haniyaLoadEnv();
    if (e.iblSlots.y != 0xffffffffu)
        return cubeTextures[NonUniformResourceIndex(e.iblSlots.y)].SampleLevel(
            samplers[NonUniformResourceIndex(e.iblSlots.w)], normalize(dir),
            saturate(roughness) * e.iblFog0.y).rgb * e.iblFog0.x;
    return ctx.ambient;
}

float3 standardLight(Surface s, LightSample l, LightContext ctx) {
    float3 n = normalize(s.normal);
    float nl = dot(n, l.direction);
    if (nl <= 0.0) return float3(0.0, 0.0, 0.0);
    float3 v = ctx.viewDir;
    float metallic = saturate(s.metallic);
    float alpha = max(s.roughness * s.roughness, 0.002);
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), s.albedo.rgb, metallic);
    float3 diffuseColor = s.albedo.rgb * (1.0 - metallic);
    float nv = max(dot(n, v), 1e-4);
    float3 h = normalize(l.direction + v);
    float nh = saturate(dot(n, h));
    float a2 = alpha * alpha;
    float denom = nh * nh * (a2 - 1.0) + 1.0;
    float dist = a2 / (PI * denom * denom);
    float k = alpha * 0.5;
    float vis = 0.25 / ((nl * (1.0 - k) + k) * (nv * (1.0 - k) + k));
    float3 fresnel = f0 + (1.0 - f0) * pow(1.0 - saturate(dot(v, h)), 5.0);
    float3 spec = dist * vis * fresnel * PI;
    return (diffuseColor * (1.0 - fresnel) + spec) * (l.radiance * l.shadow) * nl;
}

static uint _haniyaExtraBuf = 0xffffffffu;
static uint _haniyaExtraOff = 0u;

void _haniyaLoadExtraHeader(uint mat, out uint buf, out uint off) {
    uint2 hdr = buffers[pc.materials].Load2(mat * 128 + 112);
    buf = hdr.x;
    off = hdr.y;
}

uint _haniyaBufSlotAt(uint mat, uint relOff) {
    uint eb, eo;
    _haniyaLoadExtraHeader(mat, eb, eo);
    return buffers[NonUniformResourceIndex(eb)].Load(eo + relOff);
}
)";

constexpr const char* skyPrelude = R"(
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(1, 0)]] SamplerState samplers[];
[[vk::binding(2, 0)]] ByteAddressBuffer buffers[];
struct SkyConstants {
    float4 right, up, forward, eye, lens;
    uint frame, encode, pad0, pad1;
};
[[vk::push_constant]] ConstantBuffer<SkyConstants> pc;
struct FrameHeader {
    float4 ambient;
    uint lightCount, shadowLight, cascades, shadowSize;
    uint directionalCount, pad0, pad1, pad2;
};
)";

constexpr const char* skyEntries = R"(
struct SkyOut {
    float4 position : SV_Position;
    float2 ndc : NDC;
};
[shader("vertex")]
SkyOut skyVertex(uint id : SV_VertexID) {
    float2 corner = float2((id << 1) & 2, id & 2);
    float2 ndc = corner * 2.0 - 1.0;
    SkyOut o;
    o.position = float4(ndc, 1.0, 1.0);
    o.ndc = ndc;
    return o;
}
[shader("fragment")]
float4 skyFragment(SkyOut i) : SV_Target {
    float3 dir = normalize(pc.forward.xyz + pc.right.xyz * (i.ndc.x * pc.lens.x) + pc.up.xyz * (i.ndc.y * pc.lens.y));
    EnvContext env = makeEnvContext();
    float3 rgb = max(sky(dir, env), float3(0.0, 0.0, 0.0));
    if (pc.encode != 0)
        rgb = pow(rgb, float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return float4(rgb, 1.0);
}
)";
}
