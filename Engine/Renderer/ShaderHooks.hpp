#pragma once
// M2-B dual-layer Slang hook types, wrappers, and standalone sky shader template.
// Kept separate from Shaders.hpp (A1) so standard baked shaders stay compact.

namespace haniya::renderer::detail {

constexpr const char* hookPrelude = R"(
// In the space of the mesh; the instance places it in the world afterwards.
struct VertexInput {
    float3 position;
    float3 normal;
    float2 uv;
    float4 color;
    uint vertexId;
    uint instanceId;
    float2 uv1;
    float4 tangent;   // along growing u, with the side of shrinking v in w; zero when the mesh has none
};
struct DrawContext {
    float time;       // seconds of the simulation
    uint tick;
    uint material;    // for the functions of the inputs that take one; a hook does not need it
    uint instance;
    float4x4 model;   // from the mesh to the world: mul(ctx.model, float4(v.position, 1))
    float3 eye;       // of the camera, in the world
    float2 viewport;  // pixels
    float4 instanceParams;  // MeshInstance.params
    bool past;  // the hook runs once more for where things were in the previous frame
};
struct SurfaceContext {
    float time;
    uint tick;
    uint material;
    float3 eye;
    float2 viewport;
    bool frontFace;
    float3 viewDir;   // towards the camera
};
struct LightContext {
    float3 viewDir;   // towards the camera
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

// For bindMaterial() and for the functions of the inputs that take a material.
uint materialOf(uint instance) { return buffers[pc.visible].Load(instance * 16 + 8); }
uint pickOf(uint instance) { return buffers[pc.visible].Load(instance * 16 + 4); }

// The functions of haniya/scene.slang again, with the context a hook is given.
float3 sampleEnvironment(float3 dir, float roughness, EnvContext ctx) { return sampleEnvironment(dir, roughness); }
float3 sampleEnvironment(float3 dir, float roughness, AmbientContext ctx) { return sampleEnvironment(dir, roughness); }
float3 sampleIrradiance(float3 dir, AmbientContext ctx) { return sampleIrradiance(dir); }
// What the engine does without an `ambient` hook, s.occlusion included.
float3 standardAmbient(Surface s, AmbientContext ctx) { return standardAmbient(s); }
float3 standardLight(Surface s, LightSample l, LightContext ctx) { return standardLight(s, l); }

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
    _haniyaSky::_haniyaBind();
    float3 rgb = max(_haniyaSky::sky(dir, env), float3(0.0, 0.0, 0.0));
    if (pc.encode != 0)
        rgb = pow(rgb, float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return float4(rgb, 1.0);
}
)";
}
