// Mesh and generic GPU buffer uploads and partial dirty-range updates for GpuDevice.
#include "Bend.hpp"
#include "DeviceObjects.hpp"

#include <haniya/render/Half.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace haniya::renderer {
namespace {
constexpr std::uint64_t alignUp(std::uint64_t v, std::uint64_t a) noexcept {
    return (v + a - 1) / a * a;
}

detail::AttrSlotGpu absentSlot() noexcept {
    return {detail::noTexture, 0, 0, 0};
}

detail::AttrSlotGpu makeSlot(const render::VertexAttribute& attr, std::uint64_t streamOffset, std::uint32_t stride) noexcept {
    return {
        static_cast<std::uint32_t>(streamOffset),
        stride,
        attr.offset,
        (static_cast<std::uint32_t>(attr.format) << 8) | static_cast<std::uint32_t>(attr.components),
    };
}

std::uint32_t mapBufferUsage(render::BufferUsage usage) noexcept {
    using U = render::BufferUsage;
    std::uint32_t out = gpu::TransferDestination | gpu::TransferSource;  // Options::reads copies out of any of them.
    if (render::hasUsage(usage, U::Vertex)) out |= gpu::Vertex;
    if (render::hasUsage(usage, U::Index)) out |= gpu::Index;
    if (render::hasUsage(usage, U::Uniform)) out |= gpu::Uniform | gpu::Storage;
    if (render::hasUsage(usage, U::Storage)) out |= gpu::Storage;
    if (render::hasUsage(usage, U::Indirect)) out |= gpu::Indirect;
    if (render::hasUsage(usage, U::TransferDst)) out |= gpu::TransferDestination;
    return out;
}

// The mesh's own indices, then those of its levels of detail.
std::vector<std::byte> indicesOf(const render::MeshData& mesh, bool wide) {
    std::vector<std::byte> data((mesh.indices.size() + mesh.levelIndices.size()) * (wide ? 4 : 2));
    std::size_t at = 0;
    for (const auto* indices : {&mesh.indices, &mesh.levelIndices}) {
        if (wide) {
            const auto bytes = std::as_bytes(std::span(*indices));
            std::ranges::copy(bytes, data.begin() + static_cast<std::ptrdiff_t>(at));
            at += bytes.size();
            continue;
        }
        for (const auto each : *indices) {
            const auto index = static_cast<std::uint16_t>(each);
            std::memcpy(data.data() + at, &index, sizeof index);
            at += sizeof index;
        }
    }
    return data;
}

// An octahedron unfolded into 16 and 15 bits, and the sign of w; see _haniyaUnpackTangent.
std::uint32_t packTangent(const render::Vec4& t) {
    const float sum = std::abs(t.x) + std::abs(t.y) + std::abs(t.z);
    float x = t.x / sum, y = t.y / sum;
    if (t.z < 0) {
        const float fold = 1 - std::abs(y);
        y = std::copysign(1 - std::abs(x), y), x = std::copysign(fold, x);
    }
    const auto bits = [](float v, float most) { return std::uint32_t(std::clamp(v * .5f + .5f, 0.f, 1.f) * most + .5f); };
    return bits(x, 65535) | bits(y, 32767) << 16 | (t.w < 0 ? 0x80000000u : 0u);
}

void writeClusters(std::byte* at, const render::MeshData& mesh) {
    for (const auto& c : mesh.clusters) {
        detail::ClusterGpu g{{c.low.x, c.low.y, c.low.z}, -1, {c.high.x, c.high.y, c.high.z}, 0};
        for (const auto& l : mesh.levels)
            if (l.part == c.part && l.cluster == render::MeshLevel::whole) {
                g.error = render::fromHalf(render::toHalf(l.error));  // Exactly as in the records of that level.
                break;
            }
        std::memcpy(at, &g, sizeof g);
        at += sizeof g;
    }
}

using Fresh = GpuDevice::Impl::Fresh;

// The buffer of a mesh and its place in the table.
Status createMesh(gpu::Device& d, Fresh& fresh, const std::vector<std::byte>& data, std::uint32_t usage, bool aside) {
    const gpu::BufferDesc desc{data.size(), usage | gpu::TransferDestination, gpu::Memory::Device, "mesh", d.needs().meshUsage};
    HANIYA_TRY(buffer, aside ? d.createBuffer(desc) : d.createBuffer(desc, data));
    fresh.object.buffer = buffer;
    if (aside)
        if (auto e = d.fill(buffer, data)) return e;
    HANIYA_TRY(slot, d.bindless(buffer));
    fresh.object.bufferSlot = slot;
    fresh.object.totalSize = data.size();
    fresh.bytes = data.size() + fresh.indices.size();
    return {};
}

Result<std::unique_ptr<Fresh>> makeCustomMesh(gpu::Device& d, const render::MeshData& mesh, bool aside) {
    if (auto error = render::validate(mesh))
        return *error;
    const std::uint32_t vcount = render::vertexCount(mesh);
    const bool wide = vcount > 65536 ||
        std::any_of(mesh.indices.begin(), mesh.indices.end(), [](auto i) { return i > UINT16_MAX; });
    const std::uint64_t indexBytes = mesh.indices.size() * (wide ? 4ull : 2ull);
    auto indices = indicesOf(mesh, wide);
    const bool paged = indices.size() <= detail::IndexPages::largest;
    const std::uint64_t clusterBase = paged ? 0 : alignUp(indices.size(), detail::indexAlignment);
    const std::uint64_t headerBase = clusterBase + mesh.clusters.size() * sizeof(detail::ClusterGpu);
    const std::uint64_t headerBytes = sizeof(detail::MeshLayoutHeaderGpu) +
        mesh.layout.attributes.size() * sizeof(detail::NamedAttrGpu);
    std::uint64_t cursor = alignUp(headerBase + headerBytes, detail::indexAlignment);
    std::vector<std::uint64_t> streamOffsets(mesh.vertexStreams.size());
    std::vector<std::uint64_t> streamSizes(mesh.vertexStreams.size());
    for (std::size_t s = 0; s < mesh.vertexStreams.size(); ++s) {
        streamOffsets[s] = cursor;
        streamSizes[s] = mesh.vertexStreams[s].size();
        cursor = alignUp(cursor + streamSizes[s], detail::indexAlignment);
    }
    if (cursor > 0xffffffffull)
        return Error{ErrorCode::OutOfRange, "device.mesh", "a mesh is limited to 4 GiB"};

    std::vector<std::byte> data(static_cast<std::size_t>(cursor));
    if (!paged) std::ranges::copy(std::exchange(indices, {}), data.begin());
    writeClusters(data.data() + clusterBase, mesh);

    detail::MeshLayoutHeaderGpu header;
    header.namedCount = static_cast<std::uint32_t>(mesh.layout.attributes.size());
    header.pos = header.nrm = header.uv = header.col = header.uv1 = header.tangent = absentSlot();
    std::vector<detail::NamedAttrGpu> named;
    named.reserve(mesh.layout.attributes.size());
    for (const auto& attr : mesh.layout.attributes) {
        const auto slot = makeSlot(attr, streamOffsets[attr.stream], mesh.layout.streams[attr.stream].stride);
        if (attr.name == "position" || attr.name == "aPosition") header.pos = slot;
        else if (attr.name == "normal" || attr.name == "aNormal") header.nrm = slot;
        else if (attr.name == "uv" || attr.name == "aUv" || attr.name == "texcoord") header.uv = slot;
        else if (attr.name == "uv1" || attr.name == "aUv1") header.uv1 = slot;
        else if ((attr.name == "tangent" || attr.name == "aTangent") && attr.components == 4 && attr.format <= render::AttributeFormat::F16) header.tangent = slot;
        else if (attr.name == "color" || attr.name == "aColor") header.col = slot;
        const auto h = detail::fnv1a32(attr.name);
        if (std::any_of(named.begin(), named.end(), [&](const auto& e) { return e.hash == h; }))
            return Error{ErrorCode::Conflict, "mesh.layout.attributes",
                         "attribute '" + attr.name + "' collides with another attribute's 32-bit hash"};
        named.push_back({h, slot});
    }
    std::memcpy(data.data() + headerBase, &header, sizeof header);
    if (!named.empty())
        std::memcpy(data.data() + headerBase + sizeof header, named.data(), named.size() * sizeof(detail::NamedAttrGpu));
    for (std::size_t s = 0; s < mesh.vertexStreams.size(); ++s)
        if (!mesh.vertexStreams[s].empty())
            std::memcpy(data.data() + streamOffsets[s], mesh.vertexStreams[s].data(), mesh.vertexStreams[s].size());

    auto fresh = std::make_unique<Fresh>(d);
    fresh->indices = std::move(indices);
    if (auto e = createMesh(d, *fresh, data, gpu::Index | gpu::Storage | gpu::Vertex, aside)) return *e;
    auto& o = fresh->object;
    o.wideIndices = wide;
    o.customLayout = true;
    o.topology = mesh.topology;
    o.indexBytes = indexBytes;
    o.clusterBase = static_cast<std::uint32_t>(clusterBase);
    o.vertexBase = static_cast<std::uint32_t>(headerBase) | 4u;
    o.streamOffsets = std::move(streamOffsets);
    o.streamSizes = std::move(streamSizes);
    return fresh;
}

Status uploadIndexRange(gpu::Device& d, const GpuDevice::Impl::Object& o, const render::MeshData& mesh,
                        render::ByteRange r, std::uint64_t& uploadedBytes, std::uint64_t& partialUploads) {
    if (o.wideIndices) {
        const auto bytes = std::as_bytes(std::span(mesh.indices)).subspan(r.offset, r.size);
        if (auto res = d.upload(o.indices.buffer, bytes, o.indices.offset + r.offset); std::holds_alternative<Error>(res))
            return std::get<Error>(res);
        uploadedBytes += bytes.size();
        ++partialUploads;
        return {};
    }
    const std::size_t first = r.offset / sizeof(std::uint32_t);
    const std::size_t count = r.size / sizeof(std::uint32_t);
    std::vector<std::uint16_t> narrow(count);
    for (std::size_t i = 0; i < count; ++i)
        narrow[i] = static_cast<std::uint16_t>(mesh.indices[first + i]);
    const auto bytes = std::as_bytes(std::span(narrow));
    if (auto res = d.upload(o.indices.buffer, bytes, o.indices.offset + first * sizeof(std::uint16_t)); std::holds_alternative<Error>(res))
        return std::get<Error>(res);
    uploadedBytes += bytes.size();
    ++partialUploads;
    return {};
}
}

GpuDevice::GpuDevice(gpu::Device& device) : impl_(std::make_unique<Impl>()) {
    impl_->device = &device;
}

GpuDevice::~GpuDevice() {
    for (auto& [id, o] : impl_->objects)
        impl_->release(o);
    for (auto s : impl_->samplers)
        if (s)
            impl_->device->destroy(s);
}

class GpuDevice::Loaded {
public:
    std::unique_ptr<Impl::Fresh> fresh;
};

Result<std::shared_ptr<GpuDevice::Loaded>> GpuDevice::load(const render::MeshData& mesh) const {
    HANIYA_TRY(fresh, Impl::make(*impl_->device, mesh, true));
    return std::make_shared<Loaded>(std::move(fresh));
}

Result<std::shared_ptr<GpuDevice::Loaded>> GpuDevice::load(const render::TextureData& texture) const {
    HANIYA_TRY(fresh, Impl::make(*impl_->device, texture, true));
    return std::make_shared<Loaded>(std::move(fresh));
}

Result<std::uint64_t> GpuDevice::take(Loaded& loaded) { return impl_->take(*loaded.fresh); }

Result<std::uint64_t> GpuDevice::upload(const render::MeshData& mesh) {
    HANIYA_TRY(fresh, Impl::make(*impl_->device, mesh, false));
    return impl_->take(*fresh);
}

Result<std::uint64_t> GpuDevice::Impl::take(Fresh& fresh) {
    auto& o = fresh.object;
    if (o.texture && o.textureSlot != detail::noTexture) {
        HANIYA_TRY(sampler, samplerFor(o.filter, o.wrap, o.wrapV));
        o.samplerSlot = sampler;
    }
    if (o.buffer)
        if (auto e = place(o, fresh.indices)) return *e;
    uploadedBytes += fresh.bytes;
    fresh.device = nullptr;
    const auto id = next++;
    objects.emplace(id, std::move(o));
    return id;
}

Result<std::unique_ptr<Fresh>> GpuDevice::Impl::make(gpu::Device& d, const render::MeshData& mesh, bool aside) {
    HANIYA_TRY(fresh, makeStill(d, mesh, aside));
    if (mesh.bends())
        if (auto e = detail::makeBend(d, *fresh, mesh, aside)) return *e;
    return std::move(fresh);
}

Result<std::unique_ptr<Fresh>> GpuDevice::Impl::makeStill(gpu::Device& d, const render::MeshData& source, bool aside) {
    if (!source.layout.empty())
        return makeCustomMesh(d, source, aside);
    render::MeshData mesh = source;
    if (mesh.normals.empty())
        if (auto error = render::computeNormals(mesh))
            return *error;
    if (mesh.positions.empty() || mesh.indices.empty())
        return Error{ErrorCode::InvalidValue, "device.mesh", "a mesh needs positions and indices"};
    const bool wide = mesh.positions.size() > 65536 ||
        std::any_of(mesh.indices.begin(), mesh.indices.end(), [](auto i) { return i > UINT16_MAX; });
    const std::uint64_t indexBytes = mesh.indices.size() * (wide ? 4ull : 2ull);
    auto indices = indicesOf(mesh, wide);
    const bool paged = indices.size() <= detail::IndexPages::largest;
    const std::uint64_t clusterBase = paged ? 0 : alignUp(indices.size(), detail::indexAlignment);
    const std::uint64_t vertexBase = clusterBase + mesh.clusters.size() * sizeof(detail::ClusterGpu);
    // On colourless meshes separate normal data from the position/UV stream
    // so unlit, ID and shadow passes need only 20 bytes per vertex.
    const auto stride = mesh.colors.empty() ? offsetof(detail::Vertex, color) : sizeof(detail::Vertex);
    const auto vertexEnd = vertexBase + mesh.positions.size() * stride;
    const auto tangents = vertexEnd + mesh.uvs1.size() * sizeof(render::Vec2);
    const auto end = tangents + mesh.tangents.size() * sizeof(std::uint32_t);
    if (end > 0xffffffffull)
        return Error{ErrorCode::OutOfRange, "device.mesh", "a mesh is limited to 4 GiB"};
    std::vector<std::byte> data(static_cast<std::size_t>(end));
    if (!mesh.uvs1.empty())
        std::memcpy(data.data() + vertexEnd, mesh.uvs1.data(), mesh.uvs1.size() * sizeof(render::Vec2));
    for (std::size_t i = 0; i < mesh.tangents.size(); ++i) {
        const auto packed = packTangent(mesh.tangents[i]);
        std::memcpy(data.data() + tangents + i * sizeof packed, &packed, sizeof packed);
    }
    if (!paged) std::ranges::copy(std::exchange(indices, {}), data.begin());
    writeClusters(data.data() + clusterBase, mesh);
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const auto& p = mesh.positions[i];
        const auto& n = mesh.normals[i];
        const render::Vec2 uv = mesh.uvs.empty() ? render::Vec2{} : mesh.uvs[i];
        if (mesh.colors.empty()) {
            const float surface[] = {p.x, p.y, p.z, uv.x, uv.y};
            const float normal[] = {n.x, n.y, n.z};
            auto* base = data.data() + vertexBase;
            std::memcpy(base + i * sizeof surface, surface, sizeof surface);
            std::memcpy(base + mesh.positions.size() * sizeof surface + i * sizeof normal, normal, sizeof normal);
            continue;
        }
        const auto c = mesh.colors[i];
        detail::Vertex v{{p.x, p.y, p.z}, {n.x, n.y, n.z}, {uv.x, uv.y}, {c.r, c.g, c.b, c.a}};
        std::memcpy(data.data() + vertexBase + i * stride, &v, stride);
    }
    auto fresh = std::make_unique<Fresh>(d);
    fresh->indices = std::move(indices);
    if (auto e = createMesh(d, *fresh, data, gpu::Index | gpu::Storage, aside)) return *e;
    auto& o = fresh->object;
    o.wideIndices = wide;
    o.indexBytes = indexBytes;
    o.clusterBase = static_cast<std::uint32_t>(clusterBase);
    o.legacyVertexCount = static_cast<std::uint32_t>(mesh.positions.size());
    o.vertexBase = static_cast<std::uint32_t>(vertexBase) | (mesh.colors.empty() ? 2u : 0u) |
                   (mesh.uvs1.empty() ? 0u : 8u) | (mesh.tangents.empty() ? 0u : 1u);
    o.topology = mesh.topology;
    return fresh;
}

Result<bool> GpuDevice::updateMesh(std::uint64_t object, const render::MeshData& mesh,
                                   std::span<const render::VertexPatch> vertices,
                                   std::span<const render::ByteRange> indices) {
    const auto* o = impl_->find(object);
    if (!o || !o->buffer || (vertices.empty() && indices.empty()))
        return false;
    const bool custom = !mesh.layout.empty();
    if (custom != o->customLayout)
        return false;
    const std::uint32_t vcount = render::vertexCount(mesh);
    const bool wide = vcount > 65536 ||
        std::any_of(mesh.indices.begin(), mesh.indices.end(), [](auto i) { return i > UINT16_MAX; });
    const std::uint64_t indexBytes = mesh.indices.size() * (wide ? 4ull : 2ull);
    if (mesh.topology != o->topology || wide != o->wideIndices || indexBytes != o->indexBytes)
        return false;

    auto& d = *impl_->device;
    if (custom) {
        if (mesh.vertexStreams.size() != o->streamOffsets.size())
            return false;
        for (std::size_t s = 0; s < mesh.vertexStreams.size(); ++s)
            if (mesh.vertexStreams[s].size() != o->streamSizes[s])
                return false;
        for (const auto& p : vertices) {
            if (p.stream >= mesh.vertexStreams.size() || p.range.offset + p.range.size > o->streamSizes[p.stream])
                return false;
            const auto slice = std::as_bytes(std::span(mesh.vertexStreams[p.stream]).subspan(p.range.offset, p.range.size));
            if (auto res = d.upload(o->buffer, slice, o->streamOffsets[p.stream] + p.range.offset);
                std::holds_alternative<Error>(res))
                return std::get<Error>(res);
            impl_->uploadedBytes += slice.size();
            ++impl_->partialUploads;
        }
        for (const auto& r : indices)
            if (auto err = uploadIndexRange(d, *o, mesh, r, impl_->uploadedBytes, impl_->partialUploads))
                return *err;
        return true;
    }

    const bool compact = (o->vertexBase & 2u) != 0;
    if (mesh.positions.size() != o->legacyVertexCount || mesh.colors.empty() != compact ||
        mesh.uvs1.empty() != ((o->vertexBase & 8u) == 0) || !mesh.tangents.empty() || (o->vertexBase & 1u) != 0 ||
        (!compact && mesh.normals.empty()))
        return false;
    const std::uint64_t vertexBase = o->vertexBase & ~15u;
    for (const auto& p : vertices) {
        if (p.stream != 0)
            return false;
        const std::size_t first = p.range.offset / sizeof(render::Vec3);
        const std::size_t last = std::min(mesh.positions.size(),
            (p.range.offset + p.range.size + sizeof(render::Vec3) - 1) / sizeof(render::Vec3));
        if (first >= last)
            continue;
        const std::size_t count = last - first;
        if (compact) {
            std::vector<float> surface(count * 5);
            for (std::size_t i = 0; i < count; ++i) {
                const auto& pos = mesh.positions[first + i];
                const render::Vec2 uv = mesh.uvs.empty() ? render::Vec2{} : mesh.uvs[first + i];
                surface[i * 5 + 0] = pos.x; surface[i * 5 + 1] = pos.y; surface[i * 5 + 2] = pos.z;
                surface[i * 5 + 3] = uv.x; surface[i * 5 + 4] = uv.y;
            }
            const auto bytes = std::as_bytes(std::span(surface));
            if (auto res = d.upload(o->buffer, bytes, vertexBase + first * 20); std::holds_alternative<Error>(res))
                return std::get<Error>(res);
            impl_->uploadedBytes += bytes.size();
            ++impl_->partialUploads;
        } else {
            std::vector<detail::Vertex> verts(count);
            for (std::size_t i = 0; i < count; ++i) {
                const auto idx = first + i;
                const auto& pos = mesh.positions[idx];
                const auto n = idx < mesh.normals.size() ? mesh.normals[idx] : render::Vec3{0, 0, 1};
                const render::Vec2 uv = mesh.uvs.empty() ? render::Vec2{} : mesh.uvs[idx];
                const auto c = mesh.colors[idx];
                verts[i] = {{pos.x, pos.y, pos.z}, {n.x, n.y, n.z}, {uv.x, uv.y}, {c.r, c.g, c.b, c.a}};
            }
            const auto bytes = std::as_bytes(std::span(verts));
            if (auto res = d.upload(o->buffer, bytes, vertexBase + first * sizeof(detail::Vertex));
                std::holds_alternative<Error>(res))
                return std::get<Error>(res);
            impl_->uploadedBytes += bytes.size();
            ++impl_->partialUploads;
        }
    }
    for (const auto& r : indices)
        if (auto err = uploadIndexRange(d, *o, mesh, r, impl_->uploadedBytes, impl_->partialUploads))
            return *err;
    return true;
}

Result<std::uint64_t> GpuDevice::upload(const render::BufferData& buffer) {
    if (auto error = render::validate(buffer))
        return *error;
    auto& d = *impl_->device;
    const std::uint32_t usage = mapBufferUsage(buffer.usage);
    const std::uint64_t size = buffer.bytes();
    HANIYA_TRY(handle, d.createBuffer({size, usage, gpu::Memory::Device, "user buffer", d.needs().bufferUsage}, std::as_bytes(std::span(buffer.data))));
    std::uint32_t slotIndex = detail::noTexture;
    if (usage & gpu::Storage) {
        auto slot = d.bindless(handle);
        if (auto* error = std::get_if<Error>(&slot)) {
            d.destroy(handle);
            return *error;
        }
        slotIndex = std::get<std::uint32_t>(slot);
    }
    Impl::Object o;
    o.buffer = handle;
    o.bufferSlot = slotIndex;
    o.totalSize = size;
    impl_->uploadedBytes += buffer.data.size();
    const auto id = impl_->next++;
    impl_->objects.emplace(id, std::move(o));
    return id;
}

Result<bool> GpuDevice::updateBuffer(std::uint64_t object, const render::BufferData& buffer,
                                     std::span<const render::ByteRange> ranges) {
    const auto* o = impl_->find(object);
    if (!o || !o->buffer || ranges.empty() || buffer.bytes() != o->totalSize || buffer.data.empty())
        return false;
    auto& d = *impl_->device;
    for (const auto& r : ranges) {
        if (r.offset + r.size > buffer.data.size())
            return false;
        const auto slice = std::as_bytes(std::span(buffer.data).subspan(r.offset, r.size));
        if (auto res = d.upload(o->buffer, slice, r.offset); std::holds_alternative<Error>(res))
            return std::get<Error>(res);
        impl_->uploadedBytes += slice.size();
        ++impl_->partialUploads;
    }
    return true;
}

void GpuDevice::destroy(std::uint64_t object) {
    auto it = impl_->objects.find(object);
    if (it == impl_->objects.end())
        return;
    impl_->release(it->second);
    impl_->objects.erase(it);
}

std::size_t GpuDevice::live() const {
    return impl_->objects.size();
}

std::uint64_t GpuDevice::uploadedBytes() const noexcept {
    return impl_->uploadedBytes;
}

std::uint64_t GpuDevice::partialUploads() const noexcept {
    return impl_->partialUploads;
}
}
