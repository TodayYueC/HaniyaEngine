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
    float3 sunDir;    // towards the first directional light; up without one
    float3 sunColor;  // times its intensity; black without one
};

EnvContext makeEnvContext() {
    FrameHeader header = buffers[pc.frame].Load<FrameHeader>(0);
    EnvContext ctx;
    ctx.time = header.ambient.w;
    ctx.tick = header.pad0;
    ctx.eye = pc.eye.xyz;
    _haniyaLookBack(ctx.time, ctx.tick, ctx.eye);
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

// Shared by Legacy, Hooks, and Raw before user code (after shaderLayout and bendHelpers).
constexpr const char* vertexPullHelpers = R"(
// From the world to clip space, for SV_Position.
float4 project(float3 world) {
    float4 w = float4(world, 1.0);
    return float4(dot(pc.viewRow0, w), dot(pc.viewRow1, w), dot(pc.viewRow2, w), dot(pc.viewRow3, w));
}

// For SV_PointSize; only meshes made of points use it.
float _haniyaPointSize() { return max(float(pc.encode >> 8), 16.0) / 16.0; }

// Where the vertices of the drawn mesh are: which buffer, and the byte with flags in its low bits.
static uint2 _haniyaMeshes = uint2(0u, 0u);
uint2 _haniyaMesh() { return pc.vertices == 0xffffffffu ? _haniyaMeshes : uint2(pc.vertices, pc.vertexBase); }

// What the world says of an instance; `instance` is SV_VulkanInstanceID.
InstanceData instanceAt(uint instance) {
    // The indirect draw's first instance points into the visible list, so the Vulkan instance index
    // (which includes it) addresses the slot directly.
    uint slot = buffers[pc.visible].Load(instance * 16);
    InstanceData t = buffers[pc.instances].Load<InstanceData>(slot * 176);
    _haniyaPastInstance(slot, t);
    return t;
}

// 16 bits and 15 bits of an octahedron unfolded, and which side of it v shrinks to.
float4 _haniyaUnpackTangent(uint bits) {
    float2 f = float2(float(bits & 0xffffu) / 65535.0, float(bits >> 16 & 0x7fffu) / 32767.0) * 2.0 - 1.0;
    float3 t = float3(f, 1.0 - abs(f.x) - abs(f.y));
    float fold = saturate(-t.z);
    t.x += t.x >= 0.0 ? -fold : fold;
    t.y += t.y >= 0.0 ? -fold : fold;
    return float4(normalize(t), (bits & 0x80000000u) != 0u ? -1.0 : 1.0);
}

VertexData _haniyaVertexAt(uint vertex, uint instance) {
    // Draws of several meshes at once know theirs from the instance.
    if (pc.vertices == 0xffffffffu)
        _haniyaMeshes = buffers[pc.instances].Load2(buffers[pc.visible].Load(instance * 16) * 176 + 132);
    uint2 mesh = _haniyaMesh();
    // Low bits of the aligned vertex offset select the stream layout.
    if ((mesh.y & 5u) == 4u)
        return readCustomVertex(vertex);
    bool second = (mesh.y & 8u) != 0, sided = (mesh.y & 1u) != 0;  // a second set of texture coordinates and tangents end the buffer
    if ((mesh.y & 2u) != 0) {
        uint start = mesh.y & ~15u;
        uint bytes;
        buffers[mesh.x].GetDimensions(bytes);
        uint count = (bytes - start) / (32 + (second ? 8 : 0) + (sided ? 4 : 0));
        uint normals = start + count * 20;
        VertexData compact;
        compact.position = asfloat(buffers[mesh.x].Load3(start + vertex * 20));
        compact.normal = asfloat(buffers[mesh.x].Load3(normals + vertex * 12));
        compact.uv = asfloat(buffers[mesh.x].Load2(start + vertex * 20 + 12));
        compact.color = float4(1, 1, 1, 1);
        compact.uv1 = second ? asfloat(buffers[mesh.x].Load2(start + count * 32 + vertex * 8)) : float2(0, 0);
        compact.tangent = sided ? _haniyaUnpackTangent(buffers[mesh.x].Load(start + count * (second ? 40 : 32) + vertex * 4)) : float4(0, 0, 0, 0);
        return compact;
    }
    if (mesh.y != 5) {
        uint start = mesh.y & ~15u;
        _HaniyaPackedVertex p = buffers[mesh.x].Load<_HaniyaPackedVertex>(start + vertex * 48);
        VertexData full;
        full.position = p.position;
        full.normal = p.normal;
        full.uv = p.uv;
        full.color = p.color;
        full.uv1 = float2(0, 0);
        full.tangent = float4(0, 0, 0, 0);
        if (second || sided) {
            uint bytes;
            buffers[mesh.x].GetDimensions(bytes);
            uint count = (bytes - start) / (48 + (second ? 8 : 0) + (sided ? 4 : 0));
            if (second)
                full.uv1 = asfloat(buffers[mesh.x].Load2(start + count * 48 + vertex * 8));
            if (sided)
                full.tangent = _haniyaUnpackTangent(buffers[mesh.x].Load(start + count * (second ? 56 : 48) + vertex * 4));
        }
        return full;
    }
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
    v.uv1 = float2(0, 0);
    v.tangent = float4(0, 0, 0, 0);
    return v;
}

// A vertex of the mesh that is drawn; `vertex` is SV_VertexID.
VertexData vertexAt(uint vertex, uint instance) {
    VertexData v = _haniyaVertexAt(vertex, instance);
    _haniyaPastVertex(vertex, v.position);
    _haniyaPose(vertex, instance, v);
    return v;
}
)";

// Shared by Legacy (entries) and Hooks (hookEntries) after user code; NOT included in Raw.
constexpr const char* sharedEntryHelpers = R"(
struct VertexOut {
    float4 position : SV_Position;
    float3 world : WORLD;
    float3 normal : NORMAL;
    float4 uvs : UV;  // both sets
    float4 color : COLOR;
    float4 instance : INSTANCE;
    nointerpolation uint2 ids : IDS;  // material and layers, per instance: a draw may mix materials
    float4 tangent : TANGENT;  // in the world, zero without
};

float4 _haniyaWorldTangent(InstanceData t, float4 tangent) {
    if (tangent.w == 0.0)
        return float4(0.0, 0.0, 0.0, 0.0);
    // A mirrored instance turns the side around.
    float side = dot(cross(t.row0.xyz, t.row1.xyz), t.row2.xyz) < 0.0 ? -tangent.w : tangent.w;
    return float4(dot(t.row0.xyz, tangent.xyz), dot(t.row1.xyz, tangent.xyz), dot(t.row2.xyz, tangent.xyz), side);
}

// The ID pass needs only what the alpha mask reads, and the item's pick.
struct IdVertexOut {
    float4 position : SV_Position;
    float4 uvs : UV;  // both sets
    float4 color : COLOR;
    nointerpolation uint pick : PICK;
    nointerpolation uint material : MATERIAL;
};

// Shadow casters need only what the alpha mask reads.
struct ShadowVertexOut {
    float4 position : SV_Position;
    float4 uvs : UV;  // both sets
    float4 color : COLOR;
    nointerpolation uint material : MATERIAL;
};

// A texture's coordinates: the first set as it is, unless the material's extension says otherwise.
float2 _haniyaUv(MaterialData m, uint which, float4 uvs) {
    if (!_haniyaExtends() || m.extension == 0u)
        return uvs.xy;
    _HaniyaTextureSlot t = buffers[pc.materials].Load<_HaniyaTextureSlot>(m.extension + _haniyaSlotsAt + which * 48);
    float2 uv = t.set != 0u ? uvs.zw : uvs.xy;
    return float2(dot(t.rows.xy, uv), dot(t.rows.zw, uv)) + t.offset;
}

// One of the textures only extensions have, white when it is not set.
float4 _haniyaTexel(MaterialData m, uint which, float4 uvs) {
    _HaniyaTextureSlot t = buffers[pc.materials].Load<_HaniyaTextureSlot>(m.extension + _haniyaSlotsAt + which * 48);
    float2 uv = _haniyaUv(m, which, uvs);
    if (t.texture == 0xffffffffu)
        return float4(1, 1, 1, 1);
    return textures[NonUniformResourceIndex(t.texture)].Sample(samplers[NonUniformResourceIndex(t.sampler)], uv);
}

float4 albedoOfNoMask(MaterialData m, float4 uvs, float4 color) {
    float4 albedo = m.baseColor * color;
    if (m.texture != 0xffffffffu) {
        float2 uv = _haniyaUv(m, _texBase, uvs);
        float4 texel = textures[NonUniformResourceIndex(m.texture)].Sample(samplers[NonUniformResourceIndex(m.sampler)], uv);
        if ((m.flags & 2u) != 0u) {
            // Signed distance: 0.5 on the outline. Coverage ramps over about one pixel at any scale.
            // The second set, where a mesh has it, moves the outline out and makes its edge soft.
            float width = max(max(fwidth(texel.r), 1e-5), uvs.w);
            albedo.a *= saturate((texel.r - 0.5 + uvs.z) / width + 0.5);
        } else {
            albedo *= texel;
        }
    }
    return albedo;
}

// Drops what the alpha mask cuts away. When alpha is coverage, it becomes the part of the pixel
// inside the cut, about one pixel wide.
void _haniyaMask(MaterialData m, inout float alpha) {
    if (m.alphaMode != 1)
        return;
    if ((pc.encode & 4u) != 0u) {
        alpha = saturate((alpha - m.cutoff) / max(fwidth(alpha), 1e-4) + 0.5);
        if (alpha <= 0.0)
            discard;
    } else if (alpha < m.cutoff)
        discard;
}

// The alpha of the picture. What does not blend covers its pixel, whatever its texture has there.
float _haniyaCovered(MaterialData m, float alpha) { return m.alphaMode == 2 || (pc.encode & 4u) != 0u ? alpha : 1.0; }

float3 _haniyaEmissive(MaterialData m, float4 uvs) {
    float3 emissive = m.emissive.xyz;
    if (m.emissiveTexture != 0xffffffffu)
        emissive *= textures[NonUniformResourceIndex(m.emissiveTexture)].Sample(
            samplers[NonUniformResourceIndex(m.emissiveSampler)], _haniyaUv(m, _texEmissive, uvs)).rgb;
    return emissive;
}

// Recover the tangent frame from world-space derivatives, including the sign
// of mirrored UVs and transforms. No tangent stream is required. As in glTF, green points up in the
// picture, which is where v becomes smaller.
// Along growing u and along shrinking v, both at right angles to n: from the tangent of the mesh, or else from how uv changes
// over the triangle. False where that says nothing.
bool _haniyaTangents(float4 tangent, float2 uv, float3 world, float3 n, out float3 along, out float3 up) {
    along = tangent.xyz - n * dot(n, tangent.xyz);
    if (tangent.w != 0.0 && dot(along, along) > 1e-8) {
        along = normalize(along);
        up = cross(n, along) * sign(tangent.w);
        return true;
    }
    float2 dx = ddx(uv), dy = ddy(uv);
    float3 px = ddx(world), py = ddy(world);
    float det = dx.x * dy.y - dx.y * dy.x;
    along = up = float3(0.0, 0.0, 0.0);
    if (det * det <= 1e-10 * dot(dx, dx) * dot(dy, dy))
        return false;
    float3 du = (px * dy.y - py * dx.y) * sign(det);
    float3 dv = (py * dx.x - px * dy.x) * sign(det);
    float3 t = du - n * dot(n, du);
    float3 b = cross(n, t);
    float handedness = dot(b, dv);
    if (handedness * handedness <= 1e-10 * dot(du, du) * dot(dv, dv))
        return false;
    along = normalize(t);
    up = -normalize(b) * sign(handedness);
    return true;
}

float3 _haniyaBend(float3 v, float4 tangent, float2 uv, float3 world, float3 n) {
    float3 along, up;
    // Opposing normals may cancel during minification (including UNORM rounding).
    if (!_haniyaTangents(tangent, uv, world, n, along, up) || dot(v, v) < 1e-4)
        return n;
    return normalize(along * v.x + up * v.y + n * v.z);
}

// The normal of s turned by one as a normal map holds it: x along u, y towards smaller v, z outwards.
float3 bentNormal(Surface s, float3 tangentNormal) { return _haniyaBend(tangentNormal, s.tangent, s.uv, s.position, s.normal); }

float3 mappedNormal(uint texture, uint sampler, float scale, float4 tangent, float2 uv, float3 world, float3 n) {
    float3 v = textures[NonUniformResourceIndex(texture)].Sample(samplers[NonUniformResourceIndex(sampler)], uv).xyz * 2.0 - 1.0;
    if (v.z <= -1.0)  // The map has two channels, such as BC5.
        v.z = sqrt(saturate(1.0 - dot(v.xy, v.xy)));
    v.xy *= scale;
    return _haniyaBend(v, tangent, uv, world, n);
}

// The tangent of the mesh goes with its first set of texture coordinates.
float4 _haniyaTangentFor(MaterialData m, uint which, float4 tangent) {
    if (_haniyaExtends() && m.extension != 0u && buffers[pc.materials].Load(m.extension + _haniyaSlotsAt + which * 48 + 24) != 0u)
        return float4(0.0, 0.0, 0.0, 0.0);
    return tangent;
}

// Everything the material and its textures say about a pixel. The alpha mask is up to the caller.
Surface _haniyaSurface(MaterialData m, VertexOut i, bool front) {
    float3 geometric = normalize(i.normal);
    float3 n = geometric;
    if (m.normalTexture != 0xffffffffu)
        n = mappedNormal(m.normalTexture, m.normalSampler, m.normalScale, _haniyaTangentFor(m, _texNormal, i.tangent), _haniyaUv(m, _texNormal, i.uvs), i.world, n);
    Surface s;
    s.position = i.world;
    s.normal = front ? n : -n;
    s.tangent = float4(i.tangent.xyz, front ? i.tangent.w : -i.tangent.w);
    s.uv = i.uvs.xy;
    s.uv1 = i.uvs.zw;
    s.layers = i.ids.y;
    s.albedo = albedoOfNoMask(m, i.uvs, i.color);
    s.emissive = _haniyaEmissive(m, i.uvs);
    s.material = m.params;
    s.instance = i.instance;
    s.metallic = m.emissive.w;
    s.roughness = m.roughness;
    if (m.mrTexture != 0xffffffffu) {
        float4 mr = textures[NonUniformResourceIndex(m.mrTexture)].Sample(
            samplers[NonUniformResourceIndex(m.mrSampler)], _haniyaUv(m, _texMetallicRoughness, i.uvs));
        s.roughness *= mr.g;
        s.metallic *= mr.b;
    }
    s.occlusion = 1.0;
    if (m.occTexture != 0xffffffffu) {
        float occ = textures[NonUniformResourceIndex(m.occTexture)].Sample(
            samplers[NonUniformResourceIndex(m.occSampler)], _haniyaUv(m, _texOcclusion, i.uvs)).r;
        s.occlusion = lerp(1.0, occ, m.occlusionStrength);
    }
    s.pixel = i.position.xy;
    s.unlit = (m.flags & 1u) != 0u;
    s.f0 = float3(0.04, 0.04, 0.04);
    s.f90 = 1.0;
    s.clearcoat = 0.0;
    s.clearcoatRoughness = 0.0;
    s.clearcoatNormal = s.normal;
    s.sheen = float3(0.0, 0.0, 0.0);
    s.sheenRoughness = 0.5;
    s.anisotropy = 0.0;
    s.anisotropyDirection = float3(0.0, 0.0, 0.0);
    s.iridescence = 0.0;
    s.iridescenceIor = 1.3;
    s.iridescenceThickness = 400.0;
    if (_haniyaExtends() && m.extension != 0u) {
        _HaniyaMaterialExtension e = buffers[pc.materials].Load<_HaniyaMaterialExtension>(m.extension);
        s.f90 = e.f90 * _haniyaTexel(m, _texSpecular, i.uvs).a;
        s.f0 = min(e.f0 * _haniyaTexel(m, _texSpecularColor, i.uvs).rgb, float3(1.0, 1.0, 1.0)) * s.f90;
        if (e.clearcoat > 0.0) {
            s.clearcoat = e.clearcoat * _haniyaTexel(m, _texClearcoat, i.uvs).r;
            s.clearcoatRoughness = e.clearcoatRoughness * _haniyaTexel(m, _texClearcoatRoughness, i.uvs).g;
            _HaniyaTextureSlot t = buffers[pc.materials].Load<_HaniyaTextureSlot>(m.extension + _haniyaSlotsAt + _texClearcoatNormal * 48);
            float3 coat = geometric;
            if (t.texture != 0xffffffffu)
                coat = mappedNormal(t.texture, t.sampler, e.clearcoatNormalScale, _haniyaTangentFor(m, _texClearcoatNormal, i.tangent), _haniyaUv(m, _texClearcoatNormal, i.uvs), i.world, coat);
            s.clearcoatNormal = front ? coat : -coat;
        }
        if (_haniyaLayers() && any(e.sheen > 0.0)) {
            s.sheen = e.sheen * _haniyaTexel(m, _texSheenColor, i.uvs).rgb;
            s.sheenRoughness = e.sheenRoughness * _haniyaTexel(m, _texSheenRoughness, i.uvs).a;
        }
        if (_haniyaLayers() && e.anisotropy > 0.0) {
            // Without a picture the texel is white, which is no direction.
            bool painted = buffers[pc.materials].Load(m.extension + _haniyaSlotsAt + _texAnisotropy * 48 + 28) != 0xffffffffu;
            float4 texel = _haniyaTexel(m, _texAnisotropy, i.uvs);
            float2 own = painted ? texel.xy * 2.0 - 1.0 : float2(1.0, 0.0), turn = e.anisotropyDirection;
            float2 way = float2(own.x * turn.x - own.y * turn.y, own.x * turn.y + own.y * turn.x);
            float3 along, up;
            if (!_haniyaTangents(_haniyaTangentFor(m, _texAnisotropy, s.tangent), painted ? _haniyaUv(m, _texAnisotropy, i.uvs) : i.uvs.xy, i.world, s.normal, along, up)) {
                along = normalize(cross(abs(s.normal.y) < 0.99 ? float3(0.0, 1.0, 0.0) : float3(0.0, 0.0, 1.0), s.normal));
                up = cross(s.normal, along);
            }
            s.anisotropy = e.anisotropy * texel.b;
            s.anisotropyDirection = along * way.x + up * way.y;
        }
        if (_haniyaLayers() && e.iridescence > 0.0) {
            s.iridescence = e.iridescence * _haniyaTexel(m, _texIridescence, i.uvs).r;
            s.iridescenceIor = e.iridescenceIor;
            s.iridescenceThickness = lerp(e.iridescenceThickness.x, e.iridescenceThickness.y, _haniyaTexel(m, _texIridescenceThickness, i.uvs).g);
        }
    }
    return s;
}
)";

}  // namespace haniya::renderer::detail
