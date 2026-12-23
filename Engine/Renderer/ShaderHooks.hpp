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
    float2 uv1;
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
// For the light that comes from all around instead of from one of the lights.
struct AmbientContext {
    float3 viewDir;
    float3 eye;
    float time;
    uint tick;
    float2 viewport;
    float3 ambient;  // The uniform ambient light.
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

float3 sampleEnvironment(float3 dir, float roughness, AmbientContext ctx) {
    EnvContext env;
    env.ambient = ctx.ambient;
    return sampleEnvironment(dir, roughness, env);
}

// What a white surface facing `dir` receives from all around.
float3 sampleIrradiance(float3 dir, AmbientContext ctx) {
    EnvGpu e = _haniyaLoadEnv();
    if (e.iblSlots.x == 0xffffffffu)
        return ctx.ambient;
    return cubeTextures[NonUniformResourceIndex(e.iblSlots.x)].SampleLevel(
        samplers[NonUniformResourceIndex(e.iblSlots.w)], normalize(dir), 0.0).rgb * e.iblFog0.x;
}

// What the engine does without an `ambient` hook, s.occlusion included.
float3 standardAmbient(Surface s, AmbientContext ctx) {
    return _haniyaSurroundings(_haniyaBrdf(s), s, ctx.ambient);
}

float3 standardLight(Surface s, LightSample l, LightContext ctx) {
    _HaniyaBrdf b = _haniyaBrdf(s);
    float nl = dot(b.n, l.direction);
    if (nl <= 0.0) return float3(0.0, 0.0, 0.0);
    return _haniyaReflected(b, l.direction, nl) * (l.radiance * l.shadow);
}

static uint _haniyaExtraBuf = 0xffffffffu;
static uint _haniyaExtraOff = 0u;

void _haniyaLoadExtraHeader(uint mat, out uint buf, out uint off) {
    uint2 hdr = buffers[pc.materials].Load2(mat * 128 + 112);
    buf = _haniyaPast ? _haniyaView.extra : hdr.x;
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
void _haniyaLookBack(inout float time, inout uint tick, inout float3 eye) {}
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
