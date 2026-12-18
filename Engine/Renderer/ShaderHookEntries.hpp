#pragma once
// M2-B dual-layer Slang hook entry points (split from ShaderHooks.hpp under A1).

namespace haniya::renderer::detail {

constexpr const char* hookEntries = R"(
DrawContext _haniyaMakeDrawContext(InstanceData t, uint mat, uint instance) {
    FrameHeader header = buffers[pc.frame].Load<FrameHeader>(0);
    DrawContext ctx;
    ctx.time = header.ambient.w;
    ctx.tick = header.pad0;
    ctx.material = mat;
    ctx.instance = instance;
    ctx.model = float4x4(t.row0, t.row1, t.row2, float4(0.0, 0.0, 0.0, 1.0));
    ctx.eye = pc.eye.xyz;
    ctx.viewport = float2(float(header.pad1), float(header.pad2));
    ctx.instanceParams = t.params;
    return ctx;
}

VertexInput _haniyaEvalVertex(uint vertId, uint instId, InstanceData t, uint mat) {
    VertexData vd = vertexAt(vertId, instId);
    VertexInput vi;
    vi.position = vd.position;
    vi.normal = vd.normal;
    vi.uv = vd.uv;
    vi.color = vd.color;
    vi.vertexId = vertId;
    vi.instanceId = instId;
    _haniyaBindMaterial(mat);
#ifdef _HANIYA_HAS_VERTEX
    DrawContext ctx = _haniyaMakeDrawContext(t, mat, instId);
    vertex(vi, ctx);
#endif
    return vi;
}

[shader("vertex")]
VertexOut vertexMain(uint vertId : SV_VertexID, uint instId : SV_VulkanInstanceID) {
    InstanceData t = instanceAt(instId);
    uint mat = materialOf(instId);
    VertexInput vi = _haniyaEvalVertex(vertId, instId, t, mat);
    float4 p = float4(vi.position, 1.0);
    float3 world = float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p));
    VertexOut o;
    o.position = project(world);
    o.world = world;
    o.normal = float3(dot(t.normal0.xyz, vi.normal), dot(t.normal1.xyz, vi.normal), dot(t.normal2.xyz, vi.normal));
    o.uv = vi.uv;
    o.color = vi.color * t.tint;
    o.instance = t.params;
    o.material = mat;
    return o;
}

#ifdef _HANIYA_HAS_VERTEX
[shader("vertex")]
IdVertexOut idVertexMain(uint vertId : SV_VertexID, uint instId : SV_VulkanInstanceID) {
    InstanceData t = instanceAt(instId);
    uint mat = materialOf(instId);
    VertexInput vi = _haniyaEvalVertex(vertId, instId, t, mat);
    float4 p = float4(vi.position, 1.0);
    IdVertexOut o;
    o.position = project(float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p)));
    o.uv = vi.uv;
    o.color = vi.color * t.tint;
    o.pick = pickOf(instId);
    o.material = mat;
    return o;
}

[shader("fragment")]
uint idMain(IdVertexOut i) : SV_Target {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.material * 128);
    float4 a = albedoOfNoMask(m, i.uv, i.color);
    if (m.alphaMode == 1 && a.a < m.cutoff) discard;
    return i.pick;
}

[shader("vertex")]
ShadowVertexOut shadowVertexMain(uint vertId : SV_VertexID, uint instId : SV_VulkanInstanceID) {
    InstanceData t = instanceAt(instId);
    uint mat = materialOf(instId);
    VertexInput vi = _haniyaEvalVertex(vertId, instId, t, mat);
    float4 p = float4(vi.position, 1.0);
    ShadowVertexOut o;
    o.position = project(float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p)));
    o.uv = vi.uv;
    o.color = vi.color * t.tint;
    o.material = mat;
    return o;
}

[shader("fragment")]
void shadowMain(ShadowVertexOut i) {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.material * 128);
    float4 a = albedoOfNoMask(m, i.uv, i.color);
    if (m.alphaMode == 1 && a.a < m.cutoff) discard;
}
#endif

#ifdef _HANIYA_HAS_LIGHT
float3 _haniyaHookLighting(Surface s, EnvContext env) {
    FrameHeader header = buffers[pc.frame].Load<FrameHeader>(0);
    float3 n = normalize(s.normal);
    float3 v = normalize(pc.eye.xyz - s.position);
    float metallic = saturate(s.metallic);
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), s.albedo.rgb, metallic);
    float3 diffuseColor = s.albedo.rgb * (1.0 - metallic);
    EnvGpu envGpu = _haniyaLoadEnv();
    float3 sum;
    if (envGpu.iblSlots.x != 0xffffffffu && envGpu.iblSlots.y != 0xffffffffu && envGpu.iblSlots.z != 0xffffffffu)
        sum = _haniyaIbl(n, v, f0, diffuseColor, s.roughness, s.occlusion);
    else
        sum = sampleEnvironment(n, s.roughness, env) * (diffuseColor + f0) * s.occlusion;
    LightContext lctx;
    lctx.viewDir = v;
    lctx.eye = pc.eye.xyz;
    lctx.time = env.time;
    lctx.tick = env.tick;
    lctx.viewport = env.viewport;
    lctx.ambient = env.ambient;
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
        if (count < clusterLights) { listAt = at; localCount = count; }
    }
    for (uint k = 0; k < header.directionalCount + localCount; ++k) {
        uint idx = k < header.directionalCount ? k
                 : listAt == 0xffffffffu ? localFirst + (k - header.directionalCount)
                 : buffers[pc.clusters].Load(listAt + 4 + (k - header.directionalCount) * 4);
        LightData ld = buffers[pc.frame].Load<LightData>(lightsOffset + idx * 64);
        LightSample ls;
        ls.radiance = lightRadiance(ld, s.position, ls.direction);
        ls.shadow = (idx == header.shadowLight) ? shadowFactor(header, s.position, n) : 1.0;
        ls.kind = uint(ld.vector.w + 0.5);
        sum += light(s, ls, lctx);
    }
    return sum;
}
#endif

[shader("fragment")]
float4 fragmentMain(VertexOut i, bool front : SV_IsFrontFace) : SV_Target {
    _haniyaBindMaterial(i.material);
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.material * 128);
    float3 n = normalize(i.normal);
    if (m.normalTexture != 0xffffffffu) n = mappedNormal(m, i, n);
    Surface s;
    s.position = i.world;
    s.normal = front ? n : -n;
    s.uv = i.uv;
    s.albedo = albedoOfNoMask(m, i.uv, i.color);
    s.emissive = m.emissive.xyz;
    if (m.emissiveTexture != 0xffffffffu)
        s.emissive *= textures[NonUniformResourceIndex(m.emissiveTexture)].Sample(samplers[NonUniformResourceIndex(m.emissiveSampler)], i.uv).rgb;
    s.material = m.params;
    s.instance = i.instance;
    s.metallic = m.emissive.w;
    s.roughness = m.roughness;
    if (m.mrTexture != 0xffffffffu) {
        float4 mr = textures[NonUniformResourceIndex(m.mrTexture)].Sample(samplers[NonUniformResourceIndex(m.mrSampler)], i.uv);
        s.roughness *= mr.g;
        s.metallic *= mr.b;
    }
    s.occlusion = 1.0;
    if (m.occTexture != 0xffffffffu) {
        float occ = textures[NonUniformResourceIndex(m.occTexture)].Sample(samplers[NonUniformResourceIndex(m.occSampler)], i.uv).r;
        s.occlusion = lerp(1.0, occ, m.occlusionStrength);
    }
    s.pixel = i.position.xy;
    s.unlit = (m.flags & 1u) != 0u;
    EnvContext env = makeEnvContext();
#ifdef _HANIYA_HAS_SURFACE
    SurfaceContext sctx;
    sctx.time = env.time;
    sctx.tick = env.tick;
    sctx.material = i.material;
    sctx.eye = pc.eye.xyz;
    sctx.viewport = env.viewport;
    sctx.frontFace = front;
    sctx.viewDir = normalize(pc.eye.xyz - s.position);
    surface(s, sctx);
#endif
    if (m.alphaMode == 1 && s.albedo.a < m.cutoff) discard;
    float3 rgb;
    if (s.unlit) {
        rgb = s.albedo.rgb + s.emissive;
    } else {
#ifdef _HANIYA_HAS_LIGHT
        rgb = _haniyaHookLighting(s, env) + s.emissive;
#else
        rgb = standardLighting(s) + s.emissive;
#endif
    }
#ifdef _HANIYA_HAS_FOG
    rgb = fog(rgb, length(pc.eye.xyz - s.position), s.position, env);
#else
    if ((pc.encode & 2u) == 0u)
        rgb = _haniyaApplyBuiltinFog(rgb, length(pc.eye.xyz - s.position), s.position);
#endif
    rgb = max(rgb, float3(0.0, 0.0, 0.0));
    if ((pc.encode & 1u) != 0u)
        rgb = pow(rgb, float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return float4(rgb, s.albedo.a);
}
)";

}  // namespace haniya::renderer::detail
