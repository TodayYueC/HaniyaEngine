#include "ResourceStore.hpp"
#include <utility>

namespace haniya::render {
Resources::Transaction::Transaction(Resources& owner) : owner_(&owner), id_(++owner.impl_->transactions) {}
Resources::Transaction::Transaction(Transaction&& other) noexcept
    : owner_(std::exchange(other.owner_, nullptr)), id_(other.id_), created_(std::move(other.created_)) {}
Resources::Transaction& Resources::Transaction::operator=(Transaction&& other) noexcept {
    if (this != &other) {
        rollback();
        owner_ = std::exchange(other.owner_, nullptr);
        id_ = other.id_;
        created_ = std::move(other.created_);
    }
    return *this;
}
Resources::Transaction::~Transaction() { rollback(); }
std::size_t Resources::Transaction::size() const noexcept { return created_.size(); }
Resources::Transaction Resources::begin() { return Transaction(*this); }

Result<MeshHandle> Resources::Transaction::mesh(MeshData data, std::string name) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = validate(data)) return *error;
    if (vertexCount(data) > impl.limits.vertices)
        return Error{ErrorCode::Exhausted, "mesh.positions", "more than " + std::to_string(impl.limits.vertices) + " vertices"};
    const auto size = bytes(data);
    if (auto error = impl.room(impl.meshes, size, "mesh")) return *error;
    const auto slot = impl.add(impl.meshes, std::move(data), std::move(name), size, id_, true);
    created_.emplace_back(MeshKind, slot);
    return MeshHandle{slot, impl.meshes.slots[slot].generation};
}

static bool atlasAppend(const TextureData* old, const TextureData& data) {
    const auto& a = data.append;
    if (!old || old->width != data.width || old->height != data.height ||
        old->format != PixelFormat::R8 || data.format != PixelFormat::R8 || old->srgb || data.srgb ||
        old->dimension != TextureDimension::Tex2D || data.dimension != TextureDimension::Tex2D ||
        old->filter != data.filter || old->wrap != data.wrap || old->wrapV != data.wrapV || old->mipmaps != data.mipmaps ||
        a.x0 >= a.x1 || a.y0 >= a.y1 || a.x1 > data.width || a.y1 > data.height ||
        (a.x1 - a.x0 == data.width && a.y1 - a.y0 == data.height))
        return false;
    const auto* before = old->pixels.data();
    const auto* after = data.pixels.data();
    std::size_t start = 0;
    for (auto y = a.y0; y < a.y1; ++y) {
        const std::size_t row = std::size_t{y} * data.width;
        if (!std::equal(before + start, before + row + a.x0, after + start)) return false;
        for (auto i = row + a.x0; i < row + a.x1; ++i)
            if (before[i] && before[i] != after[i]) return false;
        start = row + a.x1;
    }
    return std::equal(before + start, before + data.pixels.size(), after + start);
}

Result<TextureHandle> Resources::Transaction::texture(TextureData data, std::string name) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = validate(data)) return *error;
    if (auto error = impl.fits(data)) return *error;
    const auto size = data.bytes();
    if (auto error = impl.room(impl.textures, size, "texture")) return *error;
    if (data.append.previous && !atlasAppend(owner_->texture(data.append.previous), data))
        data.append = {};
    const auto slot = impl.add(impl.textures, std::move(data), std::move(name), size, id_, false);
    created_.emplace_back(TextureKind, slot);
    return TextureHandle{slot, impl.textures.slots[slot].generation};
}

Result<MaterialHandle> Resources::Transaction::material(MaterialData data, std::string name) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = validate(data)) return *error;
    if (auto error = impl.checkMaterialRefs(data, id_)) return *error;
    const auto size = bytes(data);
    if (auto error = impl.room(impl.materials, size, "material")) return *error;
    const auto slot = impl.add(impl.materials, std::move(data), std::move(name), size, id_, false);
    created_.emplace_back(MaterialKind, slot);
    return MaterialHandle{slot, impl.materials.slots[slot].generation};
}

Result<BufferHandle> Resources::Transaction::buffer(BufferData data, std::string name) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = validate(data)) return *error;
    const auto size = data.bytes();
    if (auto error = impl.room(impl.buffers, size, "buffer")) return *error;
    const auto slot = impl.add(impl.buffers, std::move(data), std::move(name), size, id_, false);
    created_.emplace_back(BufferKind, slot);
    return BufferHandle{slot, impl.buffers.slots[slot].generation};
}

Status Resources::Transaction::replace(MeshHandle handle, MeshData data) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.meshes, handle, "mesh", id_)) return error;
    auto& s = impl.meshes.slots[handle.slot];
    if (s.next && s.nextTransaction != id_)
        return Error{ErrorCode::Conflict, "mesh", "mesh " + s.name + " already has a staged replacement in another transaction"};
    if (auto error = validate(data)) return error;
    if (vertexCount(data) > impl.limits.vertices)
        return Error{ErrorCode::Exhausted, "mesh.positions", "more than " + std::to_string(impl.limits.vertices) + " vertices"};
    const auto size = bytes(data);
    if (auto error = impl.memory(size, "mesh")) return error;
    // The last replacement in a transaction counts.
    if (s.next) impl.bytes -= s.nextBytes;
    else created_.emplace_back(ReplaceMeshKind, handle.slot);
    s.next = std::make_shared<MeshVersion>(std::move(data));
    s.nextBytes = size;
    s.nextTransaction = id_;
    s.patchFromVersion = 0;
    s.stagedVertexPatches.clear();
    s.stagedIndexPatches.clear();
    impl.bytes += size;
    return {};
}

Status Resources::Transaction::replace(TextureHandle handle, TextureData data) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.textures, handle, "texture", id_)) return error;
    auto& s = impl.textures.slots[handle.slot];
    if (s.next && s.nextTransaction != id_)
        return Error{ErrorCode::Conflict, "texture", "texture " + s.name + " already has a staged replacement in another transaction"};
    if (auto error = validate(data)) return error;
    if (auto error = impl.fits(data)) return error;
    data.append = {};
    const auto size = data.bytes();
    if (auto error = impl.memory(size, "texture")) return error;
    // The last replacement in a transaction counts.
    if (s.next) impl.bytes -= s.nextBytes;
    else created_.emplace_back(ReplaceTextureKind, handle.slot);
    s.next = std::make_shared<TextureData>(std::move(data));
    s.nextBytes = size;
    s.nextTransaction = id_;
    impl.bytes += size;
    return {};
}

Status Resources::Transaction::replace(MaterialHandle handle, MaterialData data) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.materials, handle, "material", id_)) return error;
    auto& s = impl.materials.slots[handle.slot];
    if (s.next && s.nextTransaction != id_)
        return Error{ErrorCode::Conflict, "material", "material " + s.name + " already has a staged replacement in another transaction"};
    if (auto error = validate(data)) return error;
    if (auto error = impl.checkMaterialRefs(data, id_)) return error;
    const auto size = bytes(data);
    if (auto error = impl.memory(size, "material")) return error;
    // The last replacement in a transaction counts.
    if (s.next) impl.bytes -= s.nextBytes;
    else created_.emplace_back(ReplaceMaterialKind, handle.slot);
    s.next = std::make_shared<MaterialData>(std::move(data));
    s.nextBytes = size;
    s.nextTransaction = id_;
    impl.bytes += size;
    return {};
}

Status Resources::Transaction::updateVertices(MeshHandle handle, std::uint64_t byteOffset,
                                              std::span<const std::byte> patch, std::uint32_t stream) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.meshes, handle, "mesh", id_)) return error;
    auto& s = impl.meshes.slots[handle.slot];
    if (s.next && s.nextTransaction != id_)
        return Error{ErrorCode::Conflict, "mesh", "mesh " + s.name + " already has a staged update in another transaction"};
    const MeshData& cur = s.next ? static_cast<const MeshData&>(*s.next) : static_cast<const MeshData&>(*s.data);
    std::uint64_t totalBytes = 0;
    if (cur.layout.empty()) {
        if (stream != 0) return Error{ErrorCode::OutOfRange, "mesh.stream", "default mesh only has stream 0"};
        totalBytes = cur.positions.size() * sizeof(Vec3);
    } else {
        if (stream >= cur.vertexStreams.size())
            return Error{ErrorCode::OutOfRange, "mesh.stream", "vertex stream index out of range"};
        totalBytes = cur.vertexStreams[stream].size();
    }
    if (byteOffset > totalBytes || patch.size() > totalBytes - byteOffset)
        return Error{ErrorCode::OutOfRange, "mesh.vertices", "vertex update range exceeds stream size"};
    if (patch.empty()) return {};
    const bool firstStage = !s.next;
    if (firstStage) {
        const auto size = bytes(*s.data);
        if (auto error = impl.memory(size, "mesh")) return error;
        s.next = std::make_shared<MeshVersion>(static_cast<const MeshData&>(*s.data));
        s.nextBytes = size;
        s.nextTransaction = id_;
        s.patchFromVersion = s.version;
        impl.bytes += size;
    }
    auto undoFirst = [&] {
        if (firstStage) {
            impl.bytes -= s.nextBytes;
            impl.meshes.clearStaged(s);
        }
    };
    if (s.next->layout.empty()) {
        std::vector<Vec3> updated = s.next->positions;
        std::memcpy(reinterpret_cast<std::byte*>(updated.data()) + byteOffset, patch.data(), patch.size());
        const std::size_t v0 = static_cast<std::size_t>(byteOffset / sizeof(Vec3));
        const std::size_t v1 = static_cast<std::size_t>((byteOffset + patch.size() + sizeof(Vec3) - 1) / sizeof(Vec3));
        for (std::size_t i = v0; i < v1; ++i)
            if (!std::isfinite(updated[i].x) || !std::isfinite(updated[i].y) || !std::isfinite(updated[i].z)) {
                undoFirst();
                return Error{ErrorCode::InvalidValue, "mesh.positions[" + std::to_string(i) + "]", "position is not finite"};
            }
        s.next->positions = std::move(updated);
    } else {
        std::vector<std::uint8_t> updated = s.next->vertexStreams[stream];
        std::memcpy(updated.data() + byteOffset, patch.data(), patch.size());
        const auto* pos = positionAttribute(s.next->layout);
        if (pos && pos->stream == stream) {
            const auto stride = s.next->layout.streams[stream].stride;
            const std::uint32_t v0 = static_cast<std::uint32_t>(byteOffset / stride);
            const std::uint32_t v1 = static_cast<std::uint32_t>((byteOffset + patch.size() + stride - 1) / stride);
            for (std::uint32_t i = v0; i < v1; ++i) {
                Vec3 p{};
                std::memcpy(&p, updated.data() + std::size_t(i) * stride + pos->offset, sizeof(Vec3));
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                    undoFirst();
                    return Error{ErrorCode::InvalidValue, "mesh.positions[" + std::to_string(i) + "]", "position is not finite"};
                }
            }
        }
        s.next->vertexStreams[stream] = std::move(updated);
    }
    s.next->dropLevels();
    mergeVertexPatch(s.stagedVertexPatches, stream, {byteOffset, patch.size()});
    if (firstStage) created_.emplace_back(ReplaceMeshKind, handle.slot);
    return {};
}

Status Resources::Transaction::updateIndices(MeshHandle handle, std::uint64_t byteOffset,
                                             std::span<const std::byte> patch) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.meshes, handle, "mesh", id_)) return error;
    auto& s = impl.meshes.slots[handle.slot];
    if (s.next && s.nextTransaction != id_)
        return Error{ErrorCode::Conflict, "mesh", "mesh " + s.name + " already has a staged update in another transaction"};
    const MeshData& cur = s.next ? static_cast<const MeshData&>(*s.next) : static_cast<const MeshData&>(*s.data);
    if (byteOffset % sizeof(std::uint32_t) != 0 || patch.size() % sizeof(std::uint32_t) != 0)
        return Error{ErrorCode::InvalidValue, "mesh.indices", "index update offset and size must be multiples of 4"};
    const std::uint64_t totalBytes = cur.indices.size() * sizeof(std::uint32_t);
    if (byteOffset > totalBytes || patch.size() > totalBytes - byteOffset)
        return Error{ErrorCode::OutOfRange, "mesh.indices", "index update range exceeds index buffer size"};
    if (patch.empty()) return {};
    const auto verts = vertexCount(cur);
    const std::size_t count = patch.size() / sizeof(std::uint32_t);
    for (std::size_t i = 0; i < count; ++i) {
        std::uint32_t idx = 0;
        std::memcpy(&idx, patch.data() + i * sizeof(std::uint32_t), sizeof(idx));
        if (idx >= verts)
            return Error{ErrorCode::OutOfRange, "mesh.indices[" + std::to_string(byteOffset / 4 + i) + "]",
                         "index " + std::to_string(idx) + " is outside " + std::to_string(verts) + " vertices"};
    }
    const bool firstStage = !s.next;
    if (firstStage) {
        const auto size = bytes(*s.data);
        if (auto error = impl.memory(size, "mesh")) return error;
        s.next = std::make_shared<MeshVersion>(static_cast<const MeshData&>(*s.data));
        s.nextBytes = size;
        s.nextTransaction = id_;
        s.patchFromVersion = s.version;
        impl.bytes += size;
        created_.emplace_back(ReplaceMeshKind, handle.slot);
    }
    std::memcpy(reinterpret_cast<std::byte*>(s.next->indices.data()) + byteOffset, patch.data(), patch.size());
    s.next->dropLevels();
    mergeRange(s.stagedIndexPatches, {byteOffset, patch.size()});
    return {};
}

Status Resources::Transaction::updateBuffer(BufferHandle handle, std::uint64_t byteOffset,
                                            std::span<const std::byte> patch) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.buffers, handle, "buffer", id_)) return error;
    auto& s = impl.buffers.slots[handle.slot];
    if (s.next && s.nextTransaction != id_)
        return Error{ErrorCode::Conflict, "buffer", "buffer " + s.name + " already has a staged update in another transaction"};
    const BufferData& cur = s.next ? static_cast<const BufferData&>(*s.next) : static_cast<const BufferData&>(*s.data);
    if (byteOffset > cur.size || patch.size() > cur.size - byteOffset)
        return Error{ErrorCode::OutOfRange, "buffer.range", "buffer update range exceeds buffer size"};
    if (patch.empty()) return {};
    const bool firstStage = !s.next;
    if (firstStage) {
        const auto size = s.data->bytes();
        if (auto error = impl.memory(size, "buffer")) return error;
        s.next = std::make_shared<BufferVersion>(static_cast<const BufferData&>(*s.data));
        if (s.next->data.empty()) s.next->data.assign(static_cast<std::size_t>(s.next->size), 0);
        s.nextBytes = size;
        s.nextTransaction = id_;
        s.patchFromVersion = s.version;
        impl.bytes += size;
        created_.emplace_back(ReplaceBufferKind, handle.slot);
    }
    std::memcpy(s.next->data.data() + byteOffset, patch.data(), patch.size());
    mergeRange(s.stagedBufferPatches, {byteOffset, patch.size()});
    return {};
}

Status Resources::Transaction::release(MeshHandle handle) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    if (auto error = owner_->impl_->stageRelease(owner_->impl_->meshes, handle, id_, "mesh")) return error;
    created_.emplace_back(ReleaseMeshKind, handle.slot);
    return {};
}
Status Resources::Transaction::release(TextureHandle handle) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    if (auto error = owner_->impl_->stageRelease(owner_->impl_->textures, handle, id_, "texture")) return error;
    created_.emplace_back(ReleaseTextureKind, handle.slot);
    return {};
}
Status Resources::Transaction::release(MaterialHandle handle) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    if (auto error = owner_->impl_->stageRelease(owner_->impl_->materials, handle, id_, "material")) return error;
    created_.emplace_back(ReleaseMaterialKind, handle.slot);
    return {};
}
Status Resources::Transaction::release(BufferHandle handle) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    if (auto error = owner_->impl_->stageRelease(owner_->impl_->buffers, handle, id_, "buffer")) return error;
    created_.emplace_back(ReleaseBufferKind, handle.slot);
    return {};
}

Status Resources::Transaction::commit() {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    for (auto [kind, slot] : created_) owner_->impl_->finish(kind, slot, true, id_);
    if (!created_.empty()) owner_->impl_->revision = nextRevision();
    created_.clear();
    owner_ = nullptr;
    return {};
}

void Resources::Transaction::rollback() noexcept {
    if (!owner_) return;
    // Newest first, so a material goes before the texture or buffer it uses.
    for (auto it = created_.rbegin(); it != created_.rend(); ++it) owner_->impl_->finish(it->first, it->second, false, id_);
    created_.clear();
    owner_ = nullptr;
}
}
