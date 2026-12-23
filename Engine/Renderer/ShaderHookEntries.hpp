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
    _haniyaLookBack(ctx.time, ctx.tick, ctx.eye);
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
    vi.uv1 = vd.uv1;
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

VertexOut _haniyaVertex(uint vertId, uint instId) {
    InstanceData t = instanceAt(instId);
    uint mat = materialOf(instId);
    VertexInput vi = _haniyaEvalVertex(vertId, instId, t, mat);
    float4 p = float4(vi.position, 1.0);
    float3 world = float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p));
    VertexOut o;
    o.position = project(world);
    o.world = world;
    o.normal = float3(dot(t.normal0.xyz, vi.normal), dot(t.normal1.xyz, vi.normal), dot(t.normal2.xyz, vi.normal));
    o.uvs = float4(vi.uv, vi.uv1);
    o.color = vi.color * t.tint;
    o.instance = t.params;
    o.material = mat;
    return o;
}

[shader("vertex")]
VertexOut vertexMain(uint vertId : SV_VertexID, uint instId : SV_VulkanInstanceID, out float size : SV_PointSize) {
    size = _haniyaPointSize();
    return _haniyaVertex(vertId, instId);
}

float3 _haniyaPosition(uint vertId, uint instId, InstanceData t) {
    return _haniyaEvalVertex(vertId, instId, t, materialOf(instId)).position;
}

#ifdef _HANIYA_HAS_VERTEX
[shader("vertex")]
IdVertexOut idVertexMain(uint vertId : SV_VertexID, uint instId : SV_VulkanInstanceID, out float size : SV_PointSize) {
    size = _haniyaPointSize();
    InstanceData t = instanceAt(instId);
    uint mat = materialOf(instId);
    VertexInput vi = _haniyaEvalVertex(vertId, instId, t, mat);
    float4 p = float4(vi.position, 1.0);
    IdVertexOut o;
    o.position = project(float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p)));
    o.uvs = float4(vi.uv, vi.uv1);
    o.color = vi.color * t.tint;
    o.pick = pickOf(instId);
    o.material = mat;
    return o;
}

[shader("fragment")]
uint idMain(IdVertexOut i) : SV_Target {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.material * 128);
    float4 a = albedoOfNoMask(m, i.uvs, i.color);
    if (m.alphaMode == 1 && a.a < m.cutoff) discard;
    return i.pick;
}

[shader("vertex")]
ShadowVertexOut shadowVertexMain(uint vertId : SV_VertexID, uint instId : SV_VulkanInstanceID, out float size : SV_PointSize) {
    size = _haniyaPointSize();
    InstanceData t = instanceAt(instId);
    uint mat = materialOf(instId);
    VertexInput vi = _haniyaEvalVertex(vertId, instId, t, mat);
    float4 p = float4(vi.position, 1.0);
    ShadowVertexOut o;
    o.position = project(float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p)));
    o.uvs = float4(vi.uv, vi.uv1);
    o.color = vi.color * t.tint;
    o.material = mat;
    return o;
}

[shader("fragment")]
void shadowMain(ShadowVertexOut i) {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.material * 128);
    float4 a = albedoOfNoMask(m, i.uvs, i.color);
    if (m.alphaMode == 1 && a.a < m.cutoff) discard;
}
#endif

float3 _haniyaAround(Surface s, _HaniyaBrdf b, EnvContext env) {
#ifdef _HANIYA_HAS_AMBIENT
    AmbientContext around;
    around.viewDir = b.v;
    around.eye = pc.eye.xyz;
    around.time = env.time;
    around.tick = env.tick;
    around.viewport = env.viewport;
    around.ambient = env.ambient;
    return ambient(s, around);
#else
    return _haniyaSurroundings(b, s, env.ambient);
#endif
}

float3 _haniyaHookLighting(Surface s, EnvContext env) {
    FrameHeader header = buffers[pc.frame].Load<FrameHeader>(0);
    _HaniyaBrdf b = _haniyaBrdf(s);
    float3 sum = _haniyaAround(s, b, env);
#ifndef _HANIYA_HAS_LIGHT
    return _haniyaDirect(s, b, header, sum);
#else
    LightContext lctx;
    lctx.viewDir = b.v;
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
        ls.shadow = (idx == header.shadowLight) ? shadowFactor(header, s.position, b.n) : 1.0;
        ls.kind = uint(ld.vector.w + 0.5);
        sum += light(s, ls, lctx);
    }
    return sum;
#endif
}

// The surface after its hook, before the alpha mask.
Surface _haniyaHooked(MaterialData m, VertexOut i, bool front, EnvContext env) {
    _haniyaBindMaterial(i.material);
    Surface s = _haniyaSurface(m, i, front);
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
    return s;
}

float _haniyaAlpha(MaterialData m, VertexOut i, bool front) { return _haniyaHooked(m, i, front, makeEnvContext()).albedo.a; }

[shader("fragment")]
float4 fragmentMain(VertexOut i, bool front : SV_IsFrontFace) : SV_Target {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.material * 128);
    EnvContext env = makeEnvContext();
    Surface s = _haniyaHooked(m, i, front, env);
    _haniyaMask(m, s.albedo.a);
    float3 rgb;
    if (s.unlit) {
        rgb = s.albedo.rgb + s.emissive;
    } else {
        rgb = _haniyaHookLighting(s, env) + _haniyaEmitted(s);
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
