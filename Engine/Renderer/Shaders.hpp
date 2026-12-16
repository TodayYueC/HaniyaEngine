#pragma once
// Slang source of the material template. Every material module is `prelude + parameter macros +
// user code + entry points`; the standard material's user code is `shade(s) = standard(s)`.
// Layouts here mirror the structures in Renderer.cpp.

namespace haniya::renderer::detail {
constexpr const char* prelude = R"(
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(1, 0)]] SamplerState samplers[];
[[vk::binding(2, 0)]] ByteAddressBuffer buffers[];

// Per view and per draw; rows of the view-projection matrix keep the layout explicit.
struct Constants {
    float4 viewRow0, viewRow1, viewRow2, viewRow3;
    float4 eye;          // xyz camera position
    uint frame;          // frame buffer: header and lights
    uint instances;      // instance buffer
    uint instanceBase;   // first instance of this draw
    uint vertices;       // mesh buffer
    uint vertexBase;     // byte offset of the vertices in the mesh buffer
    uint materials;      // material buffer
    uint material;       // index into it
    uint pad;
};
[[vk::push_constant]] ConstantBuffer<Constants> pc;

struct VertexData { float3 position; float3 normal; float2 uv; float4 color; };
struct InstanceData {
    float4 row0, row1, row2;       // world transform rows
    float4 normal0, normal1, normal2;  // inverse-transpose rows
    float4 tint;
    float4 params;
    uint pick; uint pad0, pad1, pad2;
};
struct MaterialData {
    float4 baseColor;
    float4 emissive;  // w = metallic
    float4 params;
    float roughness, cutoff;
    uint alphaMode, texture;
    uint sampler, doubleSided, pad0, pad1;
};
struct FrameHeader { float4 ambient; uint lightCount, encode, pad0, pad1; };
struct LightData {
    float4 vector;  // direction (directional) or position; w = kind (0 directional, 1 point, 2 spot)
    float4 color;   // linear colour times intensity; w = range
    float4 spot;    // xyz direction; w = cos(outer)
    float4 extra;   // x = cos(inner)
};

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
    // Ambient light from a uniform surrounding: diffuse plus reflection at normal incidence.
    float3 sum = header.ambient.rgb * (diffuseColor + f0);
    for (uint i = 0; i < header.lightCount; ++i) {
        LightData light = buffers[pc.frame].Load<LightData>(32 + i * 64);
        float3 l;
        float3 radiance = lightRadiance(light, s.position, l);
        float nl = dot(n, l);
        if (nl <= 0.0)
            continue;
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
    return float4(standardLighting(s) + s.emissive, s.albedo.a);
}
)";

// Entry points, after the material's own code.
constexpr const char* entries = R"(
struct VertexOut {
    float4 position : SV_Position;
    float3 world : WORLD;
    float3 normal : NORMAL;
    float2 uv : UV;
    float4 color : COLOR;
    float4 instance : INSTANCE;
};

// The ID pass needs only what the alpha mask reads, and the item's pick.
struct IdVertexOut {
    float4 position : SV_Position;
    float2 uv : UV;
    float4 color : COLOR;
    nointerpolation uint pick : PICK;
};

float4 project(float3 world) {
    float4 w = float4(world, 1.0);
    return float4(dot(pc.viewRow0, w), dot(pc.viewRow1, w), dot(pc.viewRow2, w), dot(pc.viewRow3, w));
}

[shader("vertex")]
VertexOut vertexMain(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    VertexData v = buffers[pc.vertices].Load<VertexData>(pc.vertexBase + vertex * 48);
    uint index = pc.instanceBase + instance;
    InstanceData t = buffers[pc.instances].Load<InstanceData>(index * 144);
    float4 p = float4(v.position, 1.0);
    float3 world = float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p));
    VertexOut o;
    o.position = project(world);
    o.world = world;
    o.normal = float3(dot(t.normal0.xyz, v.normal), dot(t.normal1.xyz, v.normal), dot(t.normal2.xyz, v.normal));
    o.uv = v.uv;
    o.color = v.color * t.tint;
    o.instance = t.params;
    return o;
}

[shader("vertex")]
IdVertexOut idVertexMain(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    VertexData v = buffers[pc.vertices].Load<VertexData>(pc.vertexBase + vertex * 48);
    InstanceData t = buffers[pc.instances].Load<InstanceData>((pc.instanceBase + instance) * 144);
    float4 p = float4(v.position, 1.0);
    IdVertexOut o;
    o.position = project(float3(dot(t.row0, p), dot(t.row1, p), dot(t.row2, p)));
    o.uv = v.uv;
    o.color = v.color * t.tint;
    o.pick = t.pick;
    return o;
}

float4 albedoOf(MaterialData m, float2 uv, float4 color) {
    float4 albedo = m.baseColor * color;
    if (m.texture != 0xffffffffu)
        albedo *= textures[NonUniformResourceIndex(m.texture)].Sample(samplers[NonUniformResourceIndex(m.sampler)], uv);
    if (m.alphaMode == 1 && albedo.a < m.cutoff)
        discard;
    return albedo;
}

Surface surface(VertexOut i, bool front) {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(pc.material * 80);
    float4 albedo = albedoOf(m, i.uv, i.color);
    Surface s;
    s.position = i.world;
    float3 n = normalize(i.normal);
    s.normal = front ? n : -n;
    s.uv = i.uv;
    s.albedo = albedo;
    s.emissive = m.emissive.xyz;
    s.material = m.params;
    s.instance = i.instance;
    s.metallic = m.emissive.w;
    s.roughness = m.roughness;
    return s;
}

[shader("fragment")]
float4 fragmentMain(VertexOut i, bool front : SV_IsFrontFace) : SV_Target {
    float4 c = shade(surface(i, front));
    float3 rgb = max(c.rgb, float3(0.0, 0.0, 0.0));
    FrameHeader header = buffers[pc.frame].Load<FrameHeader>(0);
    if (header.encode != 0)
        rgb = pow(rgb, float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    return float4(rgb, c.a);
}

[shader("fragment")]
uint idMain(IdVertexOut i) : SV_Target {
    albedoOf(buffers[pc.materials].Load<MaterialData>(pc.material * 80), i.uv, i.color);
    return i.pick;
}
)";
}
