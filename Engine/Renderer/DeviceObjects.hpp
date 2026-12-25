#pragma once
// Private device-object state shared by DeviceUpload.cpp, TextureUpload.cpp and Renderer.cpp.
#include "IndexPages.hpp"
#include "TextureFormats.hpp"
#include <haniya/renderer/Renderer.hpp>

#include <array>
#include <cstdint>
#include <memory>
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

// What the culling of one cluster needs.
struct ClusterGpu {
    float low[3], error;  // Of the finest level of the whole part, which is drawn instead where it does; negative if there is none.
    float high[3], pad;
};
static_assert(sizeof(ClusterGpu) == 32);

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
    AttrSlotGpu pos, nrm, uv, col, uv1, tangent;
};
static_assert(sizeof(AttrSlotGpu) == 16 && sizeof(NamedAttrGpu) == 20 && sizeof(MeshLayoutHeaderGpu) == 112);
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
        gpu::BufferHandle buffer;  // meshes: vertices at vertexBase, behind the indices if they are here; generic buffers: raw bytes
        detail::IndexPages::Place indices;  // of a mesh: here, or on a page with those of others
        std::uint32_t bufferSlot = detail::noTexture, vertexBase = 0;
        bool wideIndices = true;
        bool customLayout = false;
        render::Topology topology = render::Topology::Triangles;
        std::uint32_t clusterBase = 0;  // of a ClusterGpu for each of the mesh's clusters
        std::uint64_t indexBytes = 0, pagedBytes = 0;  // the latter with levels of detail, 0 if not on a page
        std::uint64_t totalSize = 0;
        gpu::BufferHandle bend;  // of a mesh that bends: its weights and shapes, see Bend.hpp
        std::uint32_t bendSlot = detail::noTexture;
        std::vector<std::uint32_t> morphAt;  // where the shapes are in it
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
    // Made, but not known to the others yet.
    struct Fresh {
        gpu::Device* device{};
        Object object;
        std::vector<std::byte> indices;  // Of a mesh, for a page.
        std::uint64_t bytes = 0;
        Fresh(gpu::Device& d) : device(&d) {}
        Fresh(const Fresh&) = delete;
        ~Fresh() {
            if (!device) return;
            if (object.buffer) device->destroy(object.buffer);
            if (object.bend) device->destroy(object.bend);
            if (object.texture) device->destroy(object.texture);
        }
    };
    // With `aside` from any thread, not through the ring that the one which draws uses.
    static Result<std::unique_ptr<Fresh>> make(gpu::Device& device, const render::MeshData& mesh, bool aside);
    static Result<std::unique_ptr<Fresh>> makeStill(gpu::Device& device, const render::MeshData& mesh, bool aside);  // without what bends it
    static Result<std::unique_ptr<Fresh>> make(gpu::Device& device, const render::TextureData& texture, bool aside);
    Result<std::uint64_t> take(Fresh& fresh);

    gpu::Device* device{};
    std::unordered_map<std::uint64_t, Object> objects;
    std::uint64_t next = 1;
    std::array<gpu::SamplerHandle, 27> samplers{};  // by filter, wrap and wrapV
    std::array<std::uint32_t, 27> samplerSlots{};
    std::uint64_t uploadedBytes = 0;
    std::uint64_t partialUploads = 0;

    detail::IndexPages pages;

    // Gives a new mesh its indices, on a page if they are not in its buffer.
    std::optional<Error> place(Object& o, std::span<const std::byte> paged) {
        o.indices = {o.buffer, 0};
        if (paged.empty()) return {};
        auto at = pages.add(*device, paged, o.wideIndices);
        if (auto* e = std::get_if<Error>(&at)) return *e;
        o.indices = std::get<detail::IndexPages::Place>(at);
        o.pagedBytes = paged.size();
        return {};
    }
    void release(Object& o) {
        if (o.pagedBytes)
            pages.remove(*device, o.indices, o.pagedBytes, o.wideIndices);
        if (o.buffer)
            device->destroy(o.buffer);
        if (o.bend)
            device->destroy(o.bend);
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
