#pragma once
// Slang source of the material template. Every material module is `prelude + parameter macros +
// user code + entry points`; the standard material's user code is `shade(s) = standard(s)`.
// Layouts here mirror the structures in Renderer.cpp.

namespace haniya::renderer::detail {
// Shared by materials and the cluster pass.
constexpr const char* lightTypes = R"(
struct LightData {
    float4 vector;  // direction (directional) or position; w = kind (0 directional, 1 point, 2 spot)
    float4 color;   // linear colour times intensity; w = range
    float4 spot;    // xyz direction; w = cos(outer)
    float4 extra;   // x = cos(inner)
};
static const uint envOffset = 288;
static const uint lightsOffset = 400;
struct ViewData {
    float4 row0, row1, row2;  // world to view
    float4 lens;              // perspective: tan(fov/2) * aspect, tan(fov/2); orthographic: half extents
    float4 depth;             // near, far, unused, 1 if orthographic
    float4 viewport;          // pixels: x, y, width, height
    uint base, pad0, pad1, pad2;
};
static const uint clusterX = 16, clusterY = 9, clusterZ = 24, clusterLights = 32;

// Depth slice of a view-space distance: logarithmic, or linear for orthographic views.
uint sliceOf(ViewData v, float distance) {
    float near = v.depth.x, far = v.depth.y;
    float f = v.depth.w > 0.5 ? (distance - near) / (far - near) : log(max(distance, near) / near) / log(far / near);
    return uint(clamp(f * float(clusterZ), 0.0, float(clusterZ - 1)));
}
)";

constexpr const char* prelude = R"(
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(0, 0)]] TextureCube cubeTextures[];
[[vk::binding(0, 0)]] Texture2DArray arrayTextures[];
[[vk::binding(1, 0)]] SamplerState samplers[];
[[vk::binding(2, 0)]] ByteAddressBuffer buffers[];

// Per view and per draw; rows of the view-projection matrix keep the layout explicit.
struct Constants {
    float4 viewRow0, viewRow1, viewRow2, viewRow3;
    float4 eye;          // xyz camera position
    uint frame;          // frame buffer: header and lights
    uint instances;      // resident instance buffer, by slot
    uint visible;        // this view's visible records (slot, pick); indexed by the instance index
    uint vertices;       // mesh buffer
    uint vertexBase;     // byte offset of the vertices in the mesh buffer
    uint materials;      // material buffer
    uint hasShadowMap;   // 1 when this pass reads the cascade atlas
    uint encode;         // 1: gamma-encode the output for an 8-bit UNORM target
    uint shadowMap;      // bindless slot of the cascade atlas when hasShadowMap is set
    uint views;          // view records, or 0xffffffff when lights are not clustered
    uint view;           // this view's record
    uint clusters;       // cluster light lists
};
[[vk::push_constant]] ConstantBuffer<Constants> pc;

struct VertexData { float3 position; float3 normal; float2 uv; float4 color; };
struct InstanceData {
    float4 row0, row1, row2;       // world transform rows
    float4 normal0, normal1, normal2;  // inverse-transpose rows
    float4 tint;
    float4 params;
    uint pad0, pad1, pad2, pad3;
    float4 low, high;  // world bounds
};
struct MaterialData {
    float4 baseColor;
    float4 emissive;  // w = metallic
    float4 params;
    float roughness, cutoff;
    uint alphaMode, texture;
    uint sampler, normalTexture, flags, normalSampler;  // flags: 1 unlit, 2 distance field
    float normalScale, occlusionStrength;
    uint mrTexture, mrSampler;
    uint occTexture, occSampler;
    uint emissiveTexture, emissiveSampler;
    uint extraBuffer, extraOffset;
    uint pad0, pad1;
};
struct CascadeData { float4 row0, row1, row2, row3; float4 info; };  // info.x: texel size in world units
struct FrameHeader {
    float4 ambient;
    uint lightCount, shadowLight, cascades, shadowSize;
    uint directionalCount, pad0, pad1, pad2;  // directional lights come first
    // Three 80-byte cascade records follow this 48-byte header, then 112-byte EnvGpu at offset 288.
};
struct EnvGpu {
    uint4 iblSlots;     // irradiance, prefilter, brdfLut, sampler
    float4 iblFog0;     // iblIntensity, prefilterMaxMip, fogEnabled, fogDensity
    float4 fog1;        // fogStart, fogEnd, fogHeight, fogHeightFalloff
    float4 fogColor;    // rgb, sunScatter
    float4 fogSunDir;   // xyz toward sun, w = nearPlane
    float4 fogSunColor; // rgb, w = farPlane
    float4 cameraExtra; // x = isOrtho
};

EnvGpu _haniyaLoadEnv() {
    return buffers[pc.frame].Load<EnvGpu>(envOffset);
}

float linearizeDepth(float d) {
    EnvGpu e = _haniyaLoadEnv();
    float n = e.fogSunDir.w;
    float f = e.fogSunColor.w;
    if (e.cameraExtra.x > 0.5)
        return n + d * (f - n);
    return (n * f) / max(f - d * (f - n), 1e-6);
}

float3 _haniyaIbl(float3 n, float3 v, float3 f0, float3 diffuseColor, float roughness, float occlusion) {
    EnvGpu e = _haniyaLoadEnv();
    float ndv = max(dot(n, v), 1e-4);
    float3 r = reflect(-v, n);
    float3 fRough = f0 + (max(float3(1.0 - roughness, 1.0 - roughness, 1.0 - roughness), f0) - f0) * pow(1.0 - ndv, 5.0);
    float3 kd = (1.0 - fRough);
    float3 irr = cubeTextures[NonUniformResourceIndex(e.iblSlots.x)].SampleLevel(
        samplers[NonUniformResourceIndex(e.iblSlots.w)], n, 0.0).rgb;
    float3 pref = cubeTextures[NonUniformResourceIndex(e.iblSlots.y)].SampleLevel(
        samplers[NonUniformResourceIndex(e.iblSlots.w)], r, saturate(roughness) * e.iblFog0.y).rgb;
    float2 brdf = textures[NonUniformResourceIndex(e.iblSlots.z)].SampleLevel(
        samplers[NonUniformResourceIndex(e.iblSlots.w)], float2(ndv, saturate(roughness)), 0.0).rg;
    float3 spec = pref * (f0 * brdf.x + brdf.y);
    return (kd * diffuseColor * irr + spec) * e.iblFog0.x * occlusion;
}

float3 _haniyaApplyBuiltinFog(float3 color, float dist, float3 worldPos) {
    EnvGpu e = _haniyaLoadEnv();
    if (e.iblFog0.z < 0.5)
        return color;
    float startD = e.fog1.x;
    if (dist <= startD)
        return color;
    float d = dist - startD;
    float dens = e.iblFog0.w;
    float distF = dens > 0.0 ? saturate(1.0 - exp(-d * dens)) : saturate(d / max(e.fog1.y - startD, 1e-4));
    float heightF = exp(-max(0.0, worldPos.y - e.fog1.z) * max(e.fog1.w, 0.0));
    float f = saturate(distF * heightF);
    float3 viewDir = normalize(worldPos - pc.eye.xyz);
    float sunAmt = pow(saturate(dot(viewDir, normalize(e.fogSunDir.xyz))), 8.0) * e.fogColor.w;
    float3 fc = lerp(e.fogColor.rgb, e.fogSunColor.rgb, saturate(sunAmt));
    return lerp(color, fc, f);
}

// What a material shades. albedo already holds base colour * tint * vertex colour * texture.
struct Surface {
    float3 position;
    float3 normal;
    float2 uv;
    float4 albedo;
    float3 emissive;
    float4 material;  // material params (named by the material's parameter list)
    float4 instance;  // instance params
    float metallic;
    float roughness;
    float2 pixel;     // render target position, for screen-space lookups
    bool unlit;       // the material asks for albedo plus emissive, without lighting
    float occlusion;  // 0..1 ambient occlusion factor
};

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
float cascadeLight(float2 at, float depth) {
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
            lit += depth <= stored + 1e-4 ? wx * wy : 0.0;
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
        CascadeData cd = buffers[pc.frame].Load<CascadeData>(48 + c * 80);
        float4 p = float4(position + normal * cd.info.x * 1.5, 1.0);
        float3 clip = float3(dot(cd.row0, p), dot(cd.row1, p), dot(cd.row2, p));
        float edge = max(abs(clip.x), abs(clip.y));
        if (edge > limit || clip.z < 0.0 || clip.z > 1.0)
            continue;
        float2 at = float2((clip.x * 0.5 + 0.5 + float(c)) * size, (0.5 - clip.y * 0.5) * size);
        float share = left * saturate((limit - edge) * 10.0);
        lit += share * cascadeLight(at, clip.z);
        left -= share;
        if (left < 0.004)
            break;
    }
    return lit + left;
}

// Metallic-roughness BRDF: Lambert diffuse and GGX specular with Smith visibility and Schlick
// Fresnel. Light colour is radiance at the surface, so diffuse needs no 1/pi.
float3 standardLighting(Surface s) {
    FrameHeader header = buffers[pc.frame].Load<FrameHeader>(0);
    float3 n = normalize(s.normal);
    float3 v = normalize(pc.eye.xyz - s.position);
    float metallic = saturate(s.metallic);
    float alpha = max(s.roughness * s.roughness, 0.002);
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), s.albedo.rgb, metallic);
    float3 diffuseColor = s.albedo.rgb * (1.0 - metallic);
    float nv = max(dot(n, v), 1e-4);
    // Ambient light from IBL cubemaps when enabled, or uniform surrounding ambient.
    EnvGpu envGpu = _haniyaLoadEnv();
    float3 sum;
    if (envGpu.iblSlots.x != 0xffffffffu && envGpu.iblSlots.y != 0xffffffffu && envGpu.iblSlots.z != 0xffffffffu)
        sum = _haniyaIbl(n, v, f0, diffuseColor, s.roughness, s.occlusion);
    else
        sum = header.ambient.rgb * (diffuseColor + f0) * s.occlusion;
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
        float nl = dot(n, l);
        if (nl <= 0.0)
            continue;
        if (i == header.shadowLight)
            radiance *= shadowFactor(header, s.position, n);
        float3 h = normalize(l + v);
        float nh = saturate(dot(n, h));
        float a2 = alpha * alpha;
        float denominator = nh * nh * (a2 - 1.0) + 1.0;
        float distribution = a2 / (PI * denominator * denominator);
        float k = alpha * 0.5;
        float visibility = 0.25 / ((nl * (1.0 - k) + k) * (nv * (1.0 - k) + k));
        float3 fresnel = f0 + (1.0 - f0) * pow(1.0 - saturate(dot(v, h)), 5.0);
        float3 specular = distribution * visibility * fresnel * PI;
        sum += (diffuseColor * (1.0 - fresnel) + specular) * radiance * nl;
    }
    return sum;
}

float4 standard(Surface s) {
    if (s.unlit)
        return float4(s.albedo.rgb + s.emissive, s.albedo.a);
    return float4(standardLighting(s) + s.emissive, s.albedo.a);
}
)";

// Entry points, after the material's own code and sharedEntryHelpers.
constexpr const char* entries = R"(
[shader("vertex")]
VertexOut vertexMain(uint vertex : SV_VertexID, uint instance : SV_VulkanInstanceID) {
    VertexData v = vertexAt(vertex, instance);
    InstanceData t = instanceAt(instance);
    float4 p = float4(v.position, 1.0);
    float3 world = float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p));
    VertexOut o;
    o.position = project(world);
    o.world = world;
    o.normal = float3(dot(t.normal0.xyz, v.normal), dot(t.normal1.xyz, v.normal), dot(t.normal2.xyz, v.normal));
    o.uv = v.uv;
    o.color = v.color * t.tint;
    o.instance = t.params;
    o.material = buffers[pc.visible].Load(instance * 16 + 8);
    return o;
}

[shader("vertex")]
IdVertexOut idVertexMain(uint vertex : SV_VertexID, uint instance : SV_VulkanInstanceID) {
    VertexData v = vertexAt(vertex, instance);
    InstanceData t = instanceAt(instance);
    float4 p = float4(v.position, 1.0);
    IdVertexOut o;
    o.position = project(float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p)));
    o.uv = v.uv;
    o.color = v.color * t.tint;
    o.pick = buffers[pc.visible].Load(instance * 16 + 4);  // picks are per frame, not resident
    o.material = buffers[pc.visible].Load(instance * 16 + 8);
    return o;
}

[shader("vertex")]
ShadowVertexOut shadowVertexMain(uint vertex : SV_VertexID, uint instance : SV_VulkanInstanceID) {
    VertexData v = vertexAt(vertex, instance);
    InstanceData t = instanceAt(instance);
    float4 p = float4(v.position, 1.0);
    ShadowVertexOut o;
    o.position = project(float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p)));
    o.uv = v.uv;
    o.color = v.color * t.tint;
    o.material = buffers[pc.visible].Load(instance * 16 + 8);
    return o;
}

float4 albedoOf(MaterialData m, float2 uv, float4 color) {
    float4 albedo = albedoOfNoMask(m, uv, color);
    if (m.alphaMode == 1 && albedo.a < m.cutoff)
        discard;
    return albedo;
}

Surface surface(VertexOut i, bool front) {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.material * 128);
    float3 n = normalize(i.normal);
    if (m.normalTexture != 0xffffffffu)
        n = mappedNormal(m, i, n);
    float4 albedo = albedoOf(m, i.uv, i.color);
    Surface s;
    s.position = i.world;
    s.normal = front ? n : -n;
    s.uv = i.uv;
    s.albedo = albedo;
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
    return s;
}

[shader("fragment")]
float4 fragmentMain(VertexOut i, bool front : SV_IsFrontFace) : SV_Target {
    Surface s = surface(i, front);
    float4 c = shade(s);
    float3 rgb = c.rgb;
    if ((pc.encode & 2u) == 0u)
        rgb = _haniyaApplyBuiltinFog(rgb, length(pc.eye.xyz - s.position), s.position);
    rgb = max(rgb, float3(0.0, 0.0, 0.0));
    if ((pc.encode & 1u) != 0u)
        rgb = pow(rgb, float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return float4(rgb, c.a);
}

// Unlit surfaces share the shadow vertex interface: no world-space
// normal, position or instance parameters need to cross the rasterizer.
[shader("fragment")]
float4 unlitMain(ShadowVertexOut i) : SV_Target {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.material * 128);
    float4 c = albedoOf(m, i.uv, i.color);
    float3 em = m.emissive.xyz;
    if (m.emissiveTexture != 0xffffffffu)
        em *= textures[NonUniformResourceIndex(m.emissiveTexture)].Sample(samplers[NonUniformResourceIndex(m.emissiveSampler)], i.uv).rgb;
    float3 rgb = max(c.rgb + em, float3(0.0, 0.0, 0.0));
    if ((pc.encode & 1u) != 0u)
        rgb = pow(rgb, float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return float4(rgb, c.a);
}

// Shadow casters write depth only; alpha-masked texels below the cutoff cast no shadow.
[shader("fragment")]
void shadowMain(ShadowVertexOut i) {
    albedoOf(buffers[pc.materials].Load<MaterialData>(i.material * 128), i.uv, i.color);
}

[shader("fragment")]
uint idMain(IdVertexOut i) : SV_Target {
    albedoOf(buffers[pc.materials].Load<MaterialData>(i.material * 128), i.uv, i.color);
    return i.pick;
}
)";

// GPU culling, in three dispatches per view with barriers between them:
// flagMain   tests each record's bounds against the frustum and prefix-sums the flags per block;
// scanMain   turns block totals into block offsets (one thread; blocks are 256 records);
// scatterMain writes visible slots in record order and one indirect draw per batch.
// Records are (slot, pick, material, 0). Scratch holds, per record, (exclusive count in block << 1) | visible, then one value per block,
// then the total. The order of visible instances never depends on thread timing.
constexpr const char* culling = R"(
[[vk::binding(2, 0)]] RWByteAddressBuffer buffers[];
struct CullConstants {
    uint cull, view, records, instances, scratch, visible, args, batches, count, batchCount, pad0, pad1;
};
[[vk::push_constant]] ConstantBuffer<CullConstants> pc;
groupshared uint sums[256];

bool inside(uint slot) {
    float3 low = asfloat(buffers[pc.instances].Load3(slot * 176 + 144));
    float3 high = asfloat(buffers[pc.instances].Load3(slot * 176 + 160));
    for (uint p = 0; p < 6; ++p) {
        float4 plane = asfloat(buffers[pc.cull].Load4(pc.view * 96 + p * 16));
        float3 corner = float3(plane.x >= 0 ? high.x : low.x, plane.y >= 0 ? high.y : low.y, plane.z >= 0 ? high.z : low.z);
        if (dot(plane.xyz, corner) + plane.w < 0)
            return false;
    }
    return true;
}

uint blocks() { return (pc.count + 255) / 256; }

[shader("compute")]
[numthreads(256, 1, 1)]
void flagMain(uint3 id : SV_DispatchThreadID, uint3 local : SV_GroupThreadID, uint3 group : SV_GroupID) {
    uint i = id.x;
    uint flag = 0;
    if (i < pc.count && inside(buffers[pc.records].Load(i * 16)))
        flag = 1;
    sums[local.x] = flag;
    GroupMemoryBarrierWithGroupSync();
    for (uint step = 1; step < 256; step <<= 1) {
        uint add = local.x >= step ? sums[local.x - step] : 0;
        GroupMemoryBarrierWithGroupSync();
        sums[local.x] += add;
        GroupMemoryBarrierWithGroupSync();
    }
    if (i < pc.count)
        buffers[pc.scratch].Store(i * 4, ((sums[local.x] - flag) << 1) | flag);
    if (local.x == 255)
        buffers[pc.scratch].Store((pc.count + group.x) * 4, sums[255]);
}

[shader("compute")]
[numthreads(1, 1, 1)]
void scanMain() {
    uint total = 0;
    for (uint b = 0; b < blocks(); ++b) {
        uint at = (pc.count + b) * 4;
        uint sum = buffers[pc.scratch].Load(at);
        buffers[pc.scratch].Store(at, total);
        total += sum;
    }
    buffers[pc.scratch].Store((pc.count + blocks()) * 4, total);
}

// Visible records before record k.
uint offsetOf(uint k) {
    if (k >= pc.count)
        return buffers[pc.scratch].Load((pc.count + blocks()) * 4);
    return buffers[pc.scratch].Load((pc.count + k / 256) * 4) + (buffers[pc.scratch].Load(k * 4) >> 1);
}

[shader("compute")]
[numthreads(256, 1, 1)]
void scatterMain(uint3 id : SV_DispatchThreadID) {
    uint i = id.x;
    if (i < pc.count && (buffers[pc.scratch].Load(i * 4) & 1) != 0)
        buffers[pc.visible].Store4(offsetOf(i) * 16, buffers[pc.records].Load4(i * 16));
    if (i < pc.batchCount) {
        uint4 b = buffers[pc.batches].Load4(i * 16);
        uint first = offsetOf(b.x);
        buffers[pc.args].Store4(i * 20, uint4(b.z, offsetOf(b.y) - first, b.w, 0));
        buffers[pc.args].Store(i * 20 + 16, first);
    }
}
)";

// Post effects: prelude, user code defining `float4 effect(float2 uv)`, then the entries.
constexpr const char* effectPrelude = R"(
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(1, 0)]] SamplerState samplers[];
struct EffectConstants { uint image; uint sampler; uint encode; uint pad; float2 texelSize; float2 pad2; };
[[vk::push_constant]] ConstantBuffer<EffectConstants> pc;
// When a pass and its input have identical extents, the current pixel bypasses the
// normalized-coordinate round trip: linear filtering can bleed a neighbour into
// an exact copy, which gamma encoding makes visible near black. An effect that
// writes a scaled target samples by uv instead.
static float2 effectPixel;
float4 source(float2 uv) {
    if (all(uv == effectPixel * pc.texelSize)) {
        uint w, h;
        textures[NonUniformResourceIndex(pc.image)].GetDimensions(w, h);
        if (all(abs(pc.texelSize * float2(w, h) - 1.0) < 1e-5))
            return textures[NonUniformResourceIndex(pc.image)].Load(int3(int2(effectPixel), 0));
    }
    return textures[NonUniformResourceIndex(pc.image)].SampleLevel(samplers[NonUniformResourceIndex(pc.sampler)], uv, 0);
}
float2 texel() { return pc.texelSize; }
)";

constexpr const char* effectEntries = R"(
struct EffectOut { float4 position : SV_Position; };
// A full-screen triangle; uv (0, 0) is the top left, like texture rows.
[shader("vertex")]
EffectOut effectVertex(uint id : SV_VertexID) {
    float2 corner = float2((id << 1) & 2, id & 2);
    EffectOut o;
    o.position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
    return o;
}
[shader("fragment")]
float4 effectFragment(EffectOut i) : SV_Target {
    effectPixel = i.position.xy;
    float4 c = effect(effectPixel * pc.texelSize);
    if (pc.encode != 0)
        c.rgb = pow(max(c.rgb, float3(0.0, 0.0, 0.0)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return c;
}
)";

// Cluster light lists: one thread per cluster tests every point and spot light's sphere against the
// cluster's view-space box. First word of the buffer counts overflowing cells; each
// list starts with its length or clusterLights to request the all-lights fallback.
constexpr const char* clustering = R"(
[[vk::binding(2, 0)]] RWByteAddressBuffer buffers[];
struct ClusterConstants { uint frame, views, clusters, view, lightCount, directionalCount, pad0, pad1; };
[[vk::push_constant]] ConstantBuffer<ClusterConstants> pc;

[shader("compute")]
[numthreads(64, 1, 1)]
void clusterMain(uint3 id : SV_DispatchThreadID) {
    uint cluster = id.x;
    if (cluster >= clusterX * clusterY * clusterZ)
        return;
    ViewData v = buffers[pc.views].Load<ViewData>(pc.view * 112);
    uint tx = cluster % clusterX, ty = (cluster / clusterX) % clusterY, tz = cluster / (clusterX * clusterY);
    float near = v.depth.x, far = v.depth.y;
    bool ortho = v.depth.w > 0.5;
    float z0 = float(tz) / float(clusterZ), z1 = float(tz + 1) / float(clusterZ);
    float d0 = ortho ? near + (far - near) * z0 : near * pow(far / near, z0);
    float d1 = ortho ? near + (far - near) * z1 : near * pow(far / near, z1);
    // Tile rows start at the top of the viewport, where clip y is +1.
    float x0 = -1.0 + 2.0 * float(tx) / float(clusterX), x1 = -1.0 + 2.0 * float(tx + 1) / float(clusterX);
    float y1 = 1.0 - 2.0 * float(ty) / float(clusterY), y0 = 1.0 - 2.0 * float(ty + 1) / float(clusterY);
    float3 low, high;
    if (ortho) {
        low = float3(x0 * v.lens.x, y0 * v.lens.y, -d1);
        high = float3(x1 * v.lens.x, y1 * v.lens.y, -d0);
    } else {
        low = float3(min(x0 * v.lens.x * d0, x0 * v.lens.x * d1), min(y0 * v.lens.y * d0, y0 * v.lens.y * d1), -d1);
        high = float3(max(x1 * v.lens.x * d0, x1 * v.lens.x * d1), max(y1 * v.lens.y * d0, y1 * v.lens.y * d1), -d0);
    }
    uint at = 4 + (v.base + cluster) * clusterLights * 4;
    uint count = 0;
    for (uint i = pc.directionalCount; i < pc.lightCount; ++i) {
        LightData l = buffers[pc.frame].Load<LightData>(lightsOffset + i * 64);
        float4 p = float4(l.vector.xyz, 1.0);
        float3 c = float3(dot(v.row0, p), dot(v.row1, p), dot(v.row2, p));
        float3 d = c - clamp(c, low, high);
        if (dot(d, d) <= l.color.w * l.color.w) {
            if (count == clusterLights - 1) {
                uint previous;
                buffers[pc.clusters].InterlockedAdd(0, 1u, previous);
                count = clusterLights;
                break;
            }
            buffers[pc.clusters].Store(at + 4 + count * 4, i);
            ++count;
        }
    }
    buffers[pc.clusters].Store(at, count);
}
)";
}
