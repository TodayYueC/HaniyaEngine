#pragma once
// Vertices in the pose of their entity, for every pass alike. Mirrors BendGpu and MorphGpu in Bend.hpp.

namespace haniya::renderer::detail {
constexpr const char* bendHelpers = R"(
struct _HaniyaPose {
    uint mesh, perVertex, joints, morphs;
    uint morphCount, stride, past, pad;
};

void _haniyaPose(uint vertex, uint instance, inout VertexData v) {
    if ((pc.encode & 8u) == 0u)
        return;
    uint at = buffers[pc.instances].Load(buffers[pc.visible].Load(instance * 16) * 176 + 140);
    if (at == 0u)
        return;
    uint poses = buffers[pc.frame].Load(156);
    _HaniyaPose p = buffers[poses].Load<_HaniyaPose>((at - 1) * 16);
    if (_haniyaPast && p.past != 0u)
        p = buffers[poses].Load<_HaniyaPose>(p.past);
    uint mesh = NonUniformResourceIndex(p.mesh);
    for (uint i = 0; i < p.morphCount; ++i) {
        uint4 m = buffers[poses].Load4(p.morphs + i * 16);  // place, first vertex, count, amount
        if (vertex - m.y >= m.z)
            continue;
        uint from = m.x + (vertex - m.y) * p.stride * 4;
        float amount = asfloat(m.w);
        v.position += asfloat(buffers[mesh].Load3(from)) * amount;
        if (p.stride > 3)
            v.normal += asfloat(buffers[mesh].Load3(from + 12)) * amount;
        if (p.stride > 6)
            v.tangent.xyz += asfloat(buffers[mesh].Load3(from + 24)) * amount;
    }
    if (p.perVertex == 0u)
        return;
    float4 rows[3] = { float4(0), float4(0), float4(0) };
    for (uint k = 0; k < p.perVertex; ++k) {
        uint packed = buffers[mesh].Load((vertex * p.perVertex + k) * 4);
        if (packed < 65536u)
            break;  // The heaviest come first.
        uint joint = p.joints + (packed & 0xffffu) * 48;
        float share = float(packed >> 16) / 65535.0;
        for (uint r = 0; r < 3; ++r)
            rows[r] += asfloat(buffers[poses].Load4(joint + r * 16)) * share;
    }
    float4 place = float4(v.position, 1.0);
    v.position = float3(dot(rows[0], place), dot(rows[1], place), dot(rows[2], place));
    // By the cofactors, so that joints of uneven size keep normals upright.
    float3 x = rows[0].xyz, y = rows[1].xyz, z = rows[2].xyz;
    float3 n = float3(dot(cross(y, z), v.normal), dot(cross(z, x), v.normal), dot(cross(x, y), v.normal));
    n = dot(cross(x, y), z) < 0.0 ? -n : n;
    float size = length(n);
    v.normal = size > 0.0 ? n / size : v.normal;
    float3 t = float3(dot(x, v.tangent.xyz), dot(y, v.tangent.xyz), dot(z, v.tangent.xyz));
    size = length(t);
    v.tangent.xyz = size > 0.0 ? t / size : v.tangent.xyz;
}
)";
}  // namespace haniya::renderer::detail
