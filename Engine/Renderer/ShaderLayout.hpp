#pragma once
// Slang custom vertex-layout pulling helpers prepended to material shaders.
// Mirrors AttrSlotGpu / NamedAttrGpu / MeshLayoutHeaderGpu in DeviceObjects.hpp.
// Uses pure-uint IEEE-754 half decoding so Slang never emits optional Float16 SPIR-V capabilities.

namespace haniya::renderer::detail {
constexpr const char* shaderLayout = R"(
struct AttrSlot {
    uint streamOffset;
    uint stride;
    uint offset;
    uint formatCount;  // (format << 8) | components
};
struct NamedAttr {
    uint hash;
    AttrSlot slot;
};
struct MeshLayoutHeader {
    uint namedCount, pad0, pad1, pad2;
    AttrSlot pos, nrm, uv, col, uv1, tangent;
};

float _haniyaHalfToFloat(uint h) {
    uint sign = (h & 0x8000u) << 16;
    uint exp = (h >> 10) & 0x1fu;
    uint mant = h & 0x3ffu;
    if (exp == 0u) {
        if (mant == 0u) return asfloat(sign);
        while ((mant & 0x400u) == 0u) { mant <<= 1; exp -= 1u; }
        mant &= 0x3ffu;
        return asfloat(sign | ((exp + 113u) << 23) | (mant << 13));
    }
    if (exp == 31u)
        return asfloat(sign | 0x7f800000u | (mant << 13));
    return asfloat(sign | ((exp + 112u) << 23) | (mant << 13));
}

uint _haniyaLoadU8(uint buf, uint addr) {
    uint word = buffers[buf].Load(addr & ~3u);
    return (word >> ((addr & 3u) * 8u)) & 0xffu;
}

uint _haniyaLoadU16(uint buf, uint addr) {
    uint word = buffers[buf].Load(addr & ~3u);
    uint shift = (addr & 3u) * 8u;
    if ((addr & 3u) <= 2u)
        return (word >> shift) & 0xffffu;
    uint hi = buffers[buf].Load((addr & ~3u) + 4u) & 0xffu;
    return ((word >> 24u) & 0xffu) | (hi << 8u);
}

uint _haniyaLoadU32(uint buf, uint addr) {
    uint rem = addr & 3u;
    if (rem == 0u) return buffers[buf].Load(addr);
    uint lo = buffers[buf].Load(addr & ~3u);
    uint hi = buffers[buf].Load((addr & ~3u) + 4u);
    return (lo >> (rem * 8u)) | (hi << ((4u - rem) * 8u));
}

float4 _haniyaLoadAttrFloat(uint buf, AttrSlot a, uint vertex, float4 fallback) {
    if (a.streamOffset == 0xffffffffu) return fallback;
    uint fmt = a.formatCount >> 8u;
    uint comps = a.formatCount & 0xffu;
    uint base = a.streamOffset + vertex * a.stride + a.offset;
    float4 r = fallback;
    [unroll] for (uint c = 0u; c < 4u; ++c) {
        if (c >= comps) break;
        float v = 0.0;
        if (fmt == 0u) v = asfloat(_haniyaLoadU32(buf, base + c * 4u));
        else if (fmt == 1u) v = _haniyaHalfToFloat(_haniyaLoadU16(buf, base + c * 2u));
        else if (fmt == 2u) v = float(_haniyaLoadU8(buf, base + c)) / 255.0;
        else if (fmt == 3u) v = float(_haniyaLoadU16(buf, base + c * 2u));
        else v = float(_haniyaLoadU32(buf, base + c * 4u));
        if (c == 0u) r.x = v;
        else if (c == 1u) r.y = v;
        else if (c == 2u) r.z = v;
        else r.w = v;
    }
    return r;
}

uint4 _haniyaLoadAttrUint(uint buf, AttrSlot a, uint vertex, uint4 fallback) {
    if (a.streamOffset == 0xffffffffu) return fallback;
    uint fmt = a.formatCount >> 8u;
    uint comps = a.formatCount & 0xffu;
    uint base = a.streamOffset + vertex * a.stride + a.offset;
    uint4 r = fallback;
    [unroll] for (uint c = 0u; c < 4u; ++c) {
        if (c >= comps) break;
        uint v = 0u;
        if (fmt == 2u) v = _haniyaLoadU8(buf, base + c);
        else if (fmt == 3u) v = _haniyaLoadU16(buf, base + c * 2u);
        else v = _haniyaLoadU32(buf, base + c * 4u);
        if (c == 0u) r.x = v;
        else if (c == 1u) r.y = v;
        else if (c == 2u) r.z = v;
        else r.w = v;
    }
    return r;
}

bool _haniyaFindNamedAttr(uint buf, uint headerBase, uint nameHash, out AttrSlot slot) {
    slot = {0xffffffffu, 0u, 0u, 0u};
    uint count = buffers[buf].Load(headerBase);
    for (uint i = 0u; i < count; ++i) {
        NamedAttr na = buffers[buf].Load<NamedAttr>(headerBase + 112u + i * 20u);
        if (na.hash == nameHash) {
            slot = na.slot;
            return true;
        }
    }
    return false;
}

float4 meshAttrFloat(uint vertex, uint nameHash, float4 fallback) {
    uint2 mesh = _haniyaMesh();
    if ((mesh.y & 5u) != 4u) return fallback;
    AttrSlot slot;
    if (!_haniyaFindNamedAttr(mesh.x, mesh.y & ~4u, nameHash, slot))
        return fallback;
    return _haniyaLoadAttrFloat(mesh.x, slot, vertex, fallback);
}

uint4 meshAttrUint(uint vertex, uint nameHash, uint4 fallback) {
    uint2 mesh = _haniyaMesh();
    if ((mesh.y & 5u) != 4u) return fallback;
    AttrSlot slot;
    if (!_haniyaFindNamedAttr(mesh.x, mesh.y & ~4u, nameHash, slot))
        return fallback;
    return _haniyaLoadAttrUint(mesh.x, slot, vertex, fallback);
}

VertexData readCustomVertex(uint vertex) {
    uint2 mesh = _haniyaMesh();
    uint headerBase = mesh.y & ~4u;
    MeshLayoutHeader h = buffers[mesh.x].Load<MeshLayoutHeader>(headerBase);
    VertexData v;
    v.position = _haniyaLoadAttrFloat(mesh.x, h.pos, vertex, float4(0, 0, 0, 1)).xyz;
    v.normal = _haniyaLoadAttrFloat(mesh.x, h.nrm, vertex, float4(0, 0, 1, 0)).xyz;
    v.uv = _haniyaLoadAttrFloat(mesh.x, h.uv, vertex, float4(0, 0, 0, 0)).xy;
    v.color = _haniyaLoadAttrFloat(mesh.x, h.col, vertex, float4(1, 1, 1, 1));
    v.uv1 = _haniyaLoadAttrFloat(mesh.x, h.uv1, vertex, float4(0, 0, 0, 0)).xy;
    v.tangent = _haniyaLoadAttrFloat(mesh.x, h.tangent, vertex, float4(0, 0, 0, 0));
    return v;
}
)";
}
