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
    float inner;    // cos
    uint layers;    // of the instances it reaches
    float natural;  // 1: fades with the square of the distance
    uint shadows;   // 1 + the first of its ShadowMap; 0 when it casts none
};
static const uint fogInputsAt = 148, skyInputsAt = 152;
static const uint lightsOffset = 160;  // the shadow maps follow the lights
struct ViewData {
    float4 row0, row1, row2;  // world to view
    float4 lens;              // half extents and centre, perspective at distance 1; 0 where the picture is no such rectangle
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
    float4 eye;          // xyz camera position, w = 1 when all lines of sight are parallel
    uint frame;          // frame buffer: header and lights
    uint instances;      // resident instance buffer, by slot
    uint visible;        // this view's visible records (slot, pick); indexed by the instance index
    uint vertices;       // mesh buffer
    uint vertexBase;     // byte offset of the vertices in the mesh buffer
    uint materials;      // material buffer
    uint hasShadowMap;   // bit 0: this pass reads the cascade atlas; above it the buffer with the inputs of its output hook
    uint encode;         // 1: gamma-encode for an 8-bit UNORM target, 2: canvas, 4: alpha is coverage, 8: meshes may be in a pose; from bit 8: point size in 1/16 pixel
    uint shadowMap;      // bindless slot of the cascade atlas when hasShadowMap is set
    uint views;          // view records, or 0xffffffff when lights are not clustered
    uint view;           // this view's record
    uint clusters;       // cluster light lists
};
[[vk::push_constant]] ConstantBuffer<Constants> pc;

struct VertexData { float3 position; float3 normal; float2 uv; float4 color; float2 uv1; float4 tangent; };  // in the space of the mesh; a tangent of zero stands for none
struct _HaniyaPackedVertex { float3 position; float3 normal; float2 uv; float4 color; };  // 48 bytes in the mesh buffer
struct InstanceData {
    float4 row0, row1, row2;       // world transform rows
    float4 normal0, normal1, normal2;  // inverse-transpose rows
    float4 tint;
    float4 params;
    uint layers, vertices, vertexBase, pose;  // the middle two: where the vertices of the mesh are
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
    uint extension, pad1;  // byte offset of a MaterialExtension in the same buffer, 0 when there is none
};
// Followed by one TextureSlot of 48 bytes per texture of the material, in the order of texBase....
struct _HaniyaMaterialExtension {
    float3 f0; float f90;  // dielectric reflectance
    float clearcoat, clearcoatRoughness, clearcoatNormalScale, pad;
    float3 sheen; float sheenRoughness;
    float anisotropy; float2 anisotropyDirection; float pad1;
    float iridescence, iridescenceIor; float2 iridescenceThickness;  // nanometres, from and to
};
static const uint _haniyaSlotsAt = 176;  // behind the start of the extension
struct _HaniyaTextureSlot {
    float4 rows;    // 2x2 matrix from mesh to texture coordinates
    float2 offset;
    uint set, texture, sampler, pad0, pad1, pad2;
};
static const uint _texBase = 0, _texNormal = 1, _texMetallicRoughness = 2, _texOcclusion = 3, _texEmissive = 4,
                  _texSpecular = 5, _texSpecularColor = 6, _texClearcoat = 7, _texClearcoatRoughness = 8, _texClearcoatNormal = 9,
                  _texSheenColor = 10, _texSheenRoughness = 11, _texAnisotropy = 12, _texIridescence = 13, _texIridescenceThickness = 14;
)";

// The scene's surroundings. Reads the frame buffer that pc names.
constexpr const char* environment = R"(
static const uint envOffset = 48;
struct EnvGpu {
    uint4 iblSlots;     // irradiance, prefilter, brdfLut, sampler
    float4 iblFog0;     // iblIntensity, prefilterMaxMip, fogEnabled, fogDensity
    float4 fog1;        // fogStart, fogEnd, fogHeight, fogHeightFalloff
    float4 fogColor;    // rgb, sunScatter
    float4 fogSunDir;   // xyz toward sun, w = nearPlane
    float4 fogSunColor; // rgb, w = farPlane
    float orthographic;
    uint fogInputs, skyInputs, pad;
};

EnvGpu _haniyaLoadEnv() {
    return buffers[pc.frame].Load<EnvGpu>(envOffset);
}

// The distance along the line of sight that a depth of the main camera's picture stands for.
float linearizeDepth(float d) {
    EnvGpu e = _haniyaLoadEnv();
    float n = e.fogSunDir.w;
    float f = e.fogSunColor.w;
    if (e.orthographic > 0.5)
        return n + d * (f - n);
    return (n * f) / max(f - d * (f - n), 1e-6);
}
)";

// What the engine knows about a frame and what a shader knows about a surface.
constexpr const char* sceneTypes = R"(
// One shadow map: a cascade of a directional light, a spot light, or a side of a point light.
struct ShadowMap {
    float4 row0, row1, row2, row3;
    float4 info;   // cascade: texel size in world units, depth from 0 to 1, normal bias in texels, depth bias; lamp: texel size at a distance of 1, near plane, normal bias, far plane
    float4 place;  // corner and size in the texture, in texels; how far the light spreads per unit, or the radius of the lamp
};
struct FrameHeader {
    float4 ambient;
    uint lightCount, lampShadows, cascades, softness;  // the texture with the maps of lamps; cascades of each directional light, above 8 bits a sampler; how many samples soft shadows take, above 16 bits how they turn
    uint directionalCount, pad0, pad1, pad2;  // directional lights come first
    // A 112-byte EnvGpu follows at envOffset, the lights at lightsOffset, then the ShadowMap that they name.
};
// The direction from a point towards the camera. Without perspective it is the same everywhere, against growing depth.
float3 _haniyaToEye(float3 position) {
    return pc.eye.w > 0.5 ? -normalize(pc.viewRow2.xyz) : normalize(pc.eye.xyz - position);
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
    float3 viewDir = -_haniyaToEye(worldPos);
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
    float2 uv1;       // second texture coordinates, zero when the mesh has none
    float3 f0;        // dielectric reflectance facing the surface; 0.04 unless the material says otherwise
    float f90;        // and at a grazing angle
    float clearcoat;  // strength of a clear lacquer over the surface
    float clearcoatRoughness;
    float3 clearcoatNormal;
    float3 sheen;     // the soft shine of cloth; black for none
    float sheenRoughness;
    float anisotropy; // how far highlights are stretched, 0..1
    float3 anisotropyDirection;  // and where to, in the world
    float iridescence;           // strength of a thin film with the colours of a soap bubble
    float iridescenceIor;
    float iridescenceThickness;  // nanometres
    uint layers;      // of the instance; lights with other layers do not reach it
    float4 tangent;   // of the mesh, along growing u, with the side of shrinking v in w; zero when the mesh has none
};
)";

// Entry points, after the material's own code and sharedEntryHelpers.
constexpr const char* entries = R"(
VertexOut _haniyaVertex(uint vertex, uint instance) {
    VertexData v = vertexAt(vertex, instance);
    InstanceData t = instanceAt(instance);
    float4 p = float4(v.position, 1.0);
    float3 world = float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p));
    VertexOut o;
    o.position = project(world);
    o.world = world;
    o.normal = float3(dot(t.normal0.xyz, v.normal), dot(t.normal1.xyz, v.normal), dot(t.normal2.xyz, v.normal));
    o.tangent = _haniyaWorldTangent(t, v.tangent);
    o.uvs = float4(v.uv, v.uv1);
    o.color = v.color * t.tint;
    o.instance = t.params;
    o.ids = uint2(buffers[pc.visible].Load(instance * 16 + 8), t.layers);
    return o;
}

float3 _haniyaPosition(uint vertex, uint instance, InstanceData t) { return vertexAt(vertex, instance).position; }
float _haniyaAlpha(MaterialData m, VertexOut i, bool front) { return albedoOfNoMask(m, i.uvs, i.color).a; }

[shader("vertex")]
VertexOut vertexMain(uint vertex : SV_VertexID, uint instance : SV_VulkanInstanceID, out float size : SV_PointSize) {
    size = _haniyaPointSize();
    return _haniyaVertex(vertex, instance);
}

[shader("vertex")]
IdVertexOut idVertexMain(uint vertex : SV_VertexID, uint instance : SV_VulkanInstanceID, out float size : SV_PointSize) {
    size = _haniyaPointSize();
    VertexData v = vertexAt(vertex, instance);
    InstanceData t = instanceAt(instance);
    float4 p = float4(v.position, 1.0);
    IdVertexOut o;
    o.position = project(float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p)));
    o.uvs = float4(v.uv, v.uv1);
    o.color = v.color * t.tint;
    o.pick = buffers[pc.visible].Load(instance * 16 + 4);  // picks are per frame, not resident
    o.material = buffers[pc.visible].Load(instance * 16 + 8);
    return o;
}

[shader("vertex")]
ShadowVertexOut shadowVertexMain(uint vertex : SV_VertexID, uint instance : SV_VulkanInstanceID, out float size : SV_PointSize) {
    size = _haniyaPointSize();
    VertexData v = vertexAt(vertex, instance);
    InstanceData t = instanceAt(instance);
    float4 p = float4(v.position, 1.0);
    ShadowVertexOut o;
    o.position = project(float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p)));
    o.uvs = float4(v.uv, v.uv1);
    o.color = v.color * t.tint;
    o.material = buffers[pc.visible].Load(instance * 16 + 8);
    return o;
}

float4 albedoOf(MaterialData m, float4 uvs, float4 color) {
    float4 albedo = albedoOfNoMask(m, uvs, color);
    if (m.alphaMode == 1 && albedo.a < m.cutoff)
        discard;
    return albedo;
}

Surface surface(VertexOut i, bool front) {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.ids.x * 128);
    Surface s = _haniyaSurface(m, i, front);
    _haniyaMask(m, s.albedo.a);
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
    return float4(rgb, _haniyaCovered(buffers[pc.materials].Load<MaterialData>(i.ids.x * 128), (pc.encode & 4u) != 0u ? s.albedo.a : c.a));
}

// Unlit surfaces share the shadow vertex interface: no world-space
// normal, position or instance parameters need to cross the rasterizer.
[shader("fragment")]
float4 unlitMain(ShadowVertexOut i) : SV_Target {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.material * 128);
    float4 c = albedoOf(m, i.uvs, i.color);
    float3 rgb = max(c.rgb + _haniyaEmissive(m, i.uvs), float3(0.0, 0.0, 0.0));
    if ((pc.encode & 1u) != 0u)
        rgb = pow(rgb, float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return float4(rgb, _haniyaCovered(m, c.a));
}

// Shadow casters write depth only; alpha-masked texels below the cutoff cast no shadow.
[shader("fragment")]
void shadowMain(ShadowVertexOut i) {
    albedoOf(buffers[pc.materials].Load<MaterialData>(i.material * 128), i.uvs, i.color);
}

[shader("fragment")]
uint idMain(IdVertexOut i) : SV_Target {
    albedoOf(buffers[pc.materials].Load<MaterialData>(i.material * 128), i.uvs, i.color);
    return i.pick;
}
)";

// GPU culling, in three dispatches per view with barriers between them:
// flagMain   tests each record's bounds against the frustum and prefix-sums the flags per block;
// scanMain   turns block totals into block offsets (one thread; blocks are 256 records);
// scatterMain writes visible slots in record order and one indirect draw per batch.
// Records are (slot, pick, material, levels of detail or glyph). A mesh with levels has all its records once per level, in batches
// one after the other; the last word then holds two half floats: the error of this level and that of the next one, in units of the mesh.
// The view's detail is the eye and how many errors of one unit fit the limit at a distance of one; negative where size does not
// depend on distance. Exactly one level of an instance is within the limit while the next is not. Large meshes fall into clusters,
// each with bounds and levels of its own, drawn unless a level of the whole mesh is within the limit. Scratch holds, per record, (exclusive count in block << 1) | visible, then one value per block,
// then the total. The order of visible instances never depends on thread timing.
constexpr const char* culling = R"(
[[vk::binding(2, 0)]] RWByteAddressBuffer buffers[];
struct CullConstants {
    uint cull, view, records, instances, scratch, visible, args, batches, count, batchCount, leveled, clusters;
};
[[vk::push_constant]] ConstantBuffer<CullConstants> pc;
groupshared uint sums[256];

struct Box { float3 low, high; };

Box boundsOf(uint slot) {
    return {asfloat(buffers[pc.instances].Load3(slot * 176 + 144)), asfloat(buffers[pc.instances].Load3(slot * 176 + 160))};
}

bool inside(Box box, uint view) {
    for (uint p = 0; p < 6; ++p) {
        float4 plane = asfloat(buffers[pc.cull].Load4(view * 112 + p * 16));
        float3 corner = float3(plane.x >= 0 ? box.high.x : box.low.x, plane.y >= 0 ? box.high.y : box.low.y, plane.z >= 0 ? box.high.z : box.low.z);
        if (dot(plane.xyz, corner) + plane.w < 0)
            return false;
    }
    return true;
}

// An error is within the limit up to this many times the largest unit that fits there.
float distanceTo(Box box, float4 detail) {
    return detail.w < 0 ? 1.0 : max(length(detail.xyz - clamp(detail.xyz, box.low, box.high)), 1e-6);
}

// Whether half a float, which is not negative, is within the limit; never where there is no level, which is written as infinite.
// f16tof32 would need cards that calculate with 16 bits, and shader compilers are free to ignore infinite numbers.
bool fits(uint h, float unit, float distance) {
    float error = h < 0x400 ? float(h) * asfloat(0x33800000) : asfloat((h << 13) + 0x38000000);
    return h < 0x7c00 && error * unit <= distance;
}

bool drawn(uint i) {
    uint4 record = buffers[pc.records].Load4(i * 16);
    uint slot = record.x, view = pc.view != 0xffffffff ? pc.view : record.y;  // plans with several views name them in their records
    Box box = boundsOf(slot);
    if (pc.leveled == 0 || record.w == 0)
        return inside(box, view);
    float4 detail = asfloat(buffers[pc.cull].Load4(view * 112 + 96));
    float4 rows[3];
    float3 squares = 0;  // of the lengths of the columns of its transform
    for (uint row = 0; row < 3; ++row) {
        rows[row] = asfloat(buffers[pc.instances].Load4(slot * 176 + row * 16));
        squares += rows[row].xyz * rows[row].xyz;
    }
    float unit = sqrt(max(squares.x, max(squares.y, squares.z))) * abs(detail.w);
    uint2 cluster = pc.clusters == 0xffffffff ? pc.clusters.xx : buffers[pc.clusters].Load2(i * 8);
    if (cluster.x != 0xffffffff) {
        float4 low = asfloat(buffers[cluster.x].Load4(cluster.y));
        float3 high = asfloat(buffers[cluster.x].Load3(cluster.y + 16));
        if (low.w >= 0 && low.w * unit <= distanceTo(box, detail))
            return false;
        float3 middle = (low.xyz + high) * 0.5, reach = (high - low.xyz) * 0.5;
        for (uint k = 0; k < 3; ++k) {
            float at = dot(rows[k].xyz, middle) + rows[k].w, off = dot(abs(rows[k].xyz), reach);
            box.low[k] = at - off;
            box.high[k] = at + off;
        }
    }
    float distance = distanceTo(box, detail);
    return fits(record.w & 0xffff, unit, distance) && !fits(record.w >> 16, unit, distance) && inside(box, view);
}

uint blocks() { return (pc.count + 255) / 256; }

[shader("compute")]
[numthreads(256, 1, 1)]
void flagMain(uint3 id : SV_DispatchThreadID, uint3 local : SV_GroupThreadID, uint3 group : SV_GroupID) {
    uint i = id.x;
    uint flag = 0;
    if (i < pc.count && drawn(i))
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
        low = float3(x0 * v.lens.x + v.lens.z, y0 * v.lens.y + v.lens.w, -d1);
        high = float3(x1 * v.lens.x + v.lens.z, y1 * v.lens.y + v.lens.w, -d0);
    } else {
        float2 a = float2(x0, y0) * v.lens.xy + v.lens.zw, b = float2(x1, y1) * v.lens.xy + v.lens.zw;
        low = float3(min(a * d0, a * d1), -d1);
        high = float3(max(b * d0, b * d1), -d0);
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
