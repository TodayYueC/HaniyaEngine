#pragma once
// Private device-object state shared by DeviceUpload.cpp, TextureUpload.cpp and Renderer.cpp.
#include "TextureFormats.hpp"
#include <haniya/renderer/Renderer.hpp>

#include <array>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace haniya::renderer {
namespace detail {
constexpr std::uint32_t noTexture = 0xffffffffu;
constexpr std::uint64_t indexAlignment = 16;

struct Vertex {
    float position[3], normal[3], uv[2], color[4];
};
static_assert(sizeof(Vertex) == 48);

inline constexpr std::uint32_t fnv1a32(std::string_view s) noexcept {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

// GPU custom-layout metadata placed at (vertexBase & ~4u) in the mesh buffer.
// Mirrors ShaderLayout.hpp.
struct AttrSlotGpu {
    std::uint32_t streamOffset = 0;  // 0xffffffffu = attribute absent
    std::uint32_t stride = 0;
    std::uint32_t offset = 0;
    std::uint32_t formatCount = 0;   // (uint32(AttributeFormat) << 8) | components
};
struct NamedAttrGpu {
    std::uint32_t hash = 0;
    AttrSlotGpu slot;
};
struct MeshLayoutHeaderGpu {
    std::uint32_t namedCount = 0, pad0 = 0, pad1 = 0, pad2 = 0;
    AttrSlotGpu pos, nrm, uv, col, uv1;
};
static_assert(sizeof(AttrSlotGpu) == 16 && sizeof(NamedAttrGpu) == 20 && sizeof(MeshLayoutHeaderGpu) == 96);
}

// Tries a gpu result; on an error returns it from the enclosing function.
#ifndef HANIYA_TRY
#define HANIYA_TRY(name, expression)                                     \
    auto name##Result = (expression);                                    \
    if (auto* name##Error = std::get_if<Error>(&name##Result))           \
        return std::move(*name##Error);                                  \
    auto name = std::get<0>(std::move(name##Result))
#endif

struct GpuDevice::Impl {
    struct Object {
        gpu::BufferHandle buffer;  // meshes: indices then vertices at vertexBase; generic buffers: raw bytes
        std::uint32_t bufferSlot = detail::noTexture, vertexBase = 0;
        bool wideIndices = true;
        bool customLayout = false;
        render::Topology topology = render::Topology::Triangles;
        std::uint64_t indexBytes = 0;
        std::uint64_t totalSize = 0;
        std::uint32_t legacyVertexCount = 0;
        std::vector<std::uint64_t> streamOffsets;
        std::vector<std::uint64_t> streamSizes;
        gpu::TextureHandle texture;
        std::uint32_t textureSlot = detail::noTexture, samplerSlot = 0;
        render::TextureDimension dimension = render::TextureDimension::Tex2D;
        render::PixelFormat format = render::PixelFormat::RGBA8;
        render::Filter filter = render::Filter::Linear;
        render::Wrap wrap = render::Wrap::Repeat, wrapV = render::Wrap::Repeat;
    };
    gpu::Device* device{};
    std::unordered_map<std::uint64_t, Object> objects;
    std::uint64_t next = 1;
    std::array<gpu::SamplerHandle, 18> samplers{};  // by filter, wrap and wrapV
    std::array<std::uint32_t, 18> samplerSlots{};
    std::uint64_t uploadedBytes = 0;
    std::uint64_t partialUploads = 0;

    void release(Object& o) {
        if (o.buffer)
            device->destroy(o.buffer);
        if (o.texture)
            device->destroy(o.texture);
    }
    const Object* find(std::uint64_t id) const {
        auto it = objects.find(id);
        return it == objects.end() ? nullptr : &it->second;
    }
    Result<std::uint32_t> samplerFor(render::Filter filter, render::Wrap wrap, std::optional<render::Wrap> wrapV = {});
};
}
