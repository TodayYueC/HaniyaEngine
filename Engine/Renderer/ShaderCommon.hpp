#pragma once
// Shared Slang shader fragments deduplicated across Legacy, Hooks, Raw, and Sky paths (A5).

namespace haniya::renderer::detail {

// Shared by hookPrelude (Hooks/Raw) and skyPrelude (Sky); both define FrameHeader, lightsOffset,
// LightData, buffers[], pc.frame, and pc.eye.
constexpr const char* envContextHelpers = R"(
struct EnvContext {
    float time;
    uint tick;
    float3 eye;
    float2 viewport;
    float3 ambient;
    float3 sunDir;
    float3 sunColor;
};

EnvContext makeEnvContext() {
    FrameHeader header = buffers[pc.frame].Load<FrameHeader>(0);
    EnvContext ctx;
    ctx.time = header.ambient.w;
    ctx.tick = header.pad0;
    ctx.eye = pc.eye.xyz;
    ctx.viewport = float2(float(header.pad1), float(header.pad2));
    ctx.ambient = header.ambient.rgb;
    if (header.directionalCount > 0) {
        LightData sun = buffers[pc.frame].Load<LightData>(lightsOffset);
        ctx.sunDir = -normalize(sun.vector.xyz);
        ctx.sunColor = sun.color.rgb;
    } else {
        ctx.sunDir = float3(0.0, 1.0, 0.0);
        ctx.sunColor = float3(0.0, 0.0, 0.0);
    }
    return ctx;
}
)";

// Shared by Legacy, Hooks, and Raw before user code (after shaderLayout).
constexpr const char* vertexPullHelpers = R"(
float4 project(float3 world) {
    float4 w = float4(world, 1.0);
    return float4(dot(pc.viewRow0, w), dot(pc.viewRow1, w), dot(pc.viewRow2, w), dot(pc.viewRow3, w));
}

// The indirect draw's first instance points into the visible list, so the Vulkan instance index
// (which includes it) addresses the slot directly.
InstanceData instanceAt(uint instance) {
    uint slot = buffers[pc.visible].Load(instance * 16);
    return buffers[pc.instances].Load<InstanceData>(slot * 176);
}

VertexData vertexAt(uint vertex, uint instance) {
    // Low bits of the aligned vertex offset select the stream layout.
    if ((pc.vertexBase & 4u) != 0)
        return readCustomVertex(vertex);
    if ((pc.vertexBase & 2u) != 0) {
        uint start = pc.vertexBase & ~2u;
        uint bytes;
        buffers[pc.vertices].GetDimensions(bytes);
        uint normals = start + ((bytes - start) / 32) * 20;
        VertexData compact;
        compact.position = asfloat(buffers[pc.vertices].Load3(start + vertex * 20));
        compact.normal = asfloat(buffers[pc.vertices].Load3(normals + vertex * 12));
        compact.uv = asfloat(buffers[pc.vertices].Load2(start + vertex * 20 + 12));
        compact.color = float4(1, 1, 1, 1);
        return compact;
    }
    if (pc.vertexBase != 1)
        return buffers[pc.vertices].Load<VertexData>(pc.vertexBase + vertex * 48);
    // A glyph batch shares the first six indices of a canonical quad. The
    // fourth visible word identifies its rectangle; slot and pick still name the label.
    uint offset = (buffers[pc.visible].Load(instance * 16 + 12) - 1) * 32;
    float4 rect = asfloat(buffers[pc.vertices].Load4(offset));
    float4 uv = asfloat(buffers[pc.vertices].Load4(offset + 16));
    bool right = vertex == 1 || vertex == 2;
    bool top = vertex >= 2;
    VertexData v;
    v.position = float3(right ? rect.z : rect.x, top ? rect.w : rect.y, 0);
    v.normal = float3(0, 0, 1);
    v.uv = float2(right ? uv.z : uv.x, top ? uv.w : uv.y);
    v.color = float4(1, 1, 1, 1);
    return v;
}
)";

// Shared by Legacy (entries) and Hooks (hookEntries) after user code; NOT included in Raw.
constexpr const char* sharedEntryHelpers = R"(
struct VertexOut {
    float4 position : SV_Position;
    float3 world : WORLD;
    float3 normal : NORMAL;
    float2 uv : UV;
    float4 color : COLOR;
    float4 instance : INSTANCE;
    nointerpolation uint material : MATERIAL;  // per instance: a draw may mix materials
};

// The ID pass needs only what the alpha mask reads, and the item's pick.
struct IdVertexOut {
    float4 position : SV_Position;
    float2 uv : UV;
    float4 color : COLOR;
    nointerpolation uint pick : PICK;
    nointerpolation uint material : MATERIAL;
};

// Shadow casters need only what the alpha mask reads.
struct ShadowVertexOut {
    float4 position : SV_Position;
    float2 uv : UV;
    float4 color : COLOR;
    nointerpolation uint material : MATERIAL;
};

float4 albedoOfNoMask(MaterialData m, float2 uv, float4 color) {
    float4 albedo = m.baseColor * color;
    if (m.texture != 0xffffffffu) {
        float4 texel = textures[NonUniformResourceIndex(m.texture)].Sample(samplers[NonUniformResourceIndex(m.sampler)], uv);
        if ((m.flags & 2u) != 0u) {
            // Signed distance: 0.5 on the outline. Coverage ramps over about one pixel at any scale.
            float width = max(fwidth(texel.r), 1e-5);
            albedo.a *= saturate((texel.r - 0.5) / width + 0.5);
        } else {
            albedo *= texel;
        }
    }
    return albedo;
}

// Recover the tangent frame from world-space derivatives, including the sign
// of mirrored UVs and transforms. No tangent stream is required.
float3 mappedNormal(MaterialData m, VertexOut i, float3 n) {
    float2 dx = ddx(i.uv), dy = ddy(i.uv);
    float3 px = ddx(i.world), py = ddy(i.world);
    float det = dx.x * dy.y - dx.y * dy.x;
    if (det * det <= 1e-10 * dot(dx, dx) * dot(dy, dy))
        return n;
    float3 du = (px * dy.y - py * dx.y) * sign(det);
    float3 dv = (py * dx.x - px * dy.x) * sign(det);
    float3 t = du - n * dot(n, du);
    float3 b = cross(n, t);
    float handedness = dot(b, dv);
    if (handedness * handedness <= 1e-10 * dot(du, du) * dot(dv, dv))
        return n;
    float3 v = textures[NonUniformResourceIndex(m.normalTexture)].SampleGrad(
        samplers[NonUniformResourceIndex(m.normalSampler)], i.uv, dx, dy).xyz * 2.0 - 1.0;
    v.xy *= m.normalScale;
    // Opposing normals may cancel during minification (including UNORM rounding).
    if (dot(v, v) < 1e-4)
        return n;
    return normalize(normalize(t) * v.x + normalize(b) * (sign(handedness) * v.y) + n * v.z);
}
)";

}  // namespace haniya::renderer::detail
