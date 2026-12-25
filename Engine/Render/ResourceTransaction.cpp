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

Result<CheckedMesh> checked(std::shared_ptr<const MeshData> mesh) {
    if (auto error = validate(*mesh)) return *error;
    auto measures = measuresOf(*mesh);
    const auto sample = sampleOf(*mesh);
    return CheckedMesh{std::move(mesh), std::move(measures), sample};
}
Result<CheckedTexture> checked(std::shared_ptr<const TextureData> texture) {
    if (auto error = validate(*texture)) return *error;
    const auto sample = sampleOf(*texture);
    return CheckedTexture{std::move(texture), sample};
}

Result<MeshHandle> Resources::Transaction::mesh(MeshData data, std::string name) {
    auto ready = checked(std::make_shared<const MeshData>(std::move(data)));
    if (auto* error = std::get_if<Error>(&ready)) return *error;
    return mesh(std::get<CheckedMesh>(std::move(ready)), std::move(name));
}
Result<MeshHandle> Resources::Transaction::mesh(CheckedMesh ready, std::string name) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = impl.vertices(*ready.data)) return *error;
    const auto size = bytes(*ready.data);
    if (auto error = impl.room(impl.meshes, size, "mesh")) return *error;
    const auto slot = impl.add(impl.meshes, std::move(ready.data), std::move(name), size, id_, true, ready.sample);
    impl.meshes.slots[slot].beside.measures = std::move(ready.measures);
    created_.emplace_back(MeshKind, slot);
    return MeshHandle{slot, impl.meshes.slots[slot].generation};
}

Result<TextureHandle> Resources::Transaction::texture(TextureData data, std::string name) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    if (auto error = validate(data)) return *error;
    const auto sample = sampleOf(data);
    return texture(CheckedTexture{std::make_shared<const TextureData>(std::move(data)), sample}, std::move(name));
}
Result<TextureHandle> Resources::Transaction::texture(CheckedTexture ready, std::string name) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = impl.fits(*ready.data)) return *error;
    const auto size = ready.data->bytes();
    if (auto error = impl.room(impl.textures, size, "texture")) return *error;
    const auto slot = impl.add(impl.textures, std::move(ready.data), std::move(name), size, id_, false, ready.sample);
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
    const auto slot = impl.add(impl.materials, std::make_shared<const MaterialData>(std::move(data)), std::move(name), size, id_, false);
    created_.emplace_back(MaterialKind, slot);
    return MaterialHandle{slot, impl.materials.slots[slot].generation};
}

Result<BufferHandle> Resources::Transaction::buffer(BufferData data, std::string name) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = validate(data)) return *error;
    const auto size = data.bytes();
    if (auto error = impl.room(impl.buffers, size, "buffer")) return *error;
    const auto slot = impl.add(impl.buffers, std::make_shared<const BufferData>(std::move(data)), std::move(name), size, id_, false);
    created_.emplace_back(BufferKind, slot);
    return BufferHandle{slot, impl.buffers.slots[slot].generation};
}

Status Resources::Transaction::replace(MeshHandle handle, MeshData data) {
    auto ready = checked(std::make_shared<const MeshData>(std::move(data)));
    if (auto* error = std::get_if<Error>(&ready)) return *error;
    return replace(handle, std::get<CheckedMesh>(std::move(ready)));
}
Status Resources::Transaction::replace(MeshHandle handle, CheckedMesh ready) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.meshes, handle, "mesh", id_)) return error;
    auto& s = impl.meshes.slots[handle.slot];
    if (s.next && s.nextTransaction != id_)
        return Error{ErrorCode::Conflict, "mesh", "mesh " + s.name + " already has a staged replacement in another transaction"};
    if (auto error = impl.vertices(*ready.data)) return error;
    const auto size = bytes(*ready.data);
    if (auto error = impl.memory(size, "mesh")) return error;
    // The last replacement in a transaction counts.
    if (s.next) impl.bytes -= s.nextBytes;
    else created_.emplace_back(ReplaceMeshKind, handle.slot);
    s.own.reset();
    s.next = std::move(ready.data);
    s.nextMeasures = std::move(ready.measures);
    s.nextBytes = size;
    s.nextTransaction = id_;
    s.patchFromVersion = 0;
    s.stagedVertexPatches.clear();
    s.stagedIndexPatches.clear();
    impl.bytes += size;
    return {};
}

Status Resources::Transaction::replace(TextureHandle handle, TextureData data) {
    auto ready = checked(std::make_shared<const TextureData>(std::move(data)));
    if (auto* error = std::get_if<Error>(&ready)) return *error;
    return replace(handle, std::get<CheckedTexture>(std::move(ready)));
}
Status Resources::Transaction::replace(TextureHandle handle, CheckedTexture ready) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.textures, handle, "texture", id_)) return error;
    auto& s = impl.textures.slots[handle.slot];
    if (s.next && s.nextTransaction != id_)
        return Error{ErrorCode::Conflict, "texture", "texture " + s.name + " already has a staged replacement in another transaction"};
    if (auto error = impl.fits(*ready.data)) return error;
    const auto size = ready.data->bytes();
    if (auto error = impl.memory(size, "texture")) return error;
    // The last replacement in a transaction counts.
    if (s.next) impl.bytes -= s.nextBytes;
    else created_.emplace_back(ReplaceTextureKind, handle.slot);
    s.own.reset();
    s.next = std::move(ready.data);
    s.nextBytes = size;
    s.nextTransaction = id_;
    s.patchFromVersion = 0;
    s.stagedRegions.clear();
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
    s.next = std::make_shared<const MaterialData>(std::move(data));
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
    const MeshData& cur = s.next ? *s.next : *s.data;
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
        s.next = s.data;
        s.nextBytes = size;
        s.nextTransaction = id_;
        s.patchFromVersion = s.version;
        impl.bytes += size;
    }
    const auto undo = [&](std::uint64_t vertex) {
        if (firstStage) {
            impl.bytes -= s.nextBytes;
            impl.meshes.clearStaged(s);
        }
        return Error{ErrorCode::InvalidValue, "mesh.positions[" + std::to_string(vertex) + "]", "position is not finite"};
    };
    // What is checked first is the patch, so that the mesh never holds a wrong one.
    const auto* position = cur.layout.empty() ? nullptr : positionAttribute(cur.layout);
    const std::uint64_t stride = cur.layout.empty() ? sizeof(Vec3) : cur.layout.streams[stream].stride;
    if (cur.layout.empty() || (position && position->stream == stream)) {
        const auto* before = cur.layout.empty() ? reinterpret_cast<const std::byte*>(cur.positions.data()) : reinterpret_cast<const std::byte*>(cur.vertexStreams[stream].data());
        const auto end = byteOffset + patch.size();
        for (auto vertex = byteOffset / stride; vertex * stride < end; ++vertex) {
            const auto at = vertex * stride + (position ? position->offset : 0);
            std::byte bytes[sizeof(Vec3)];
            std::memcpy(bytes, before + at, sizeof bytes);
            const auto from = std::max(at, byteOffset), to = std::min(at + sizeof(Vec3), end);
            if (from < to) std::memcpy(bytes + (from - at), patch.data() + (from - byteOffset), std::size_t(to - from));
            Vec3 p;
            std::memcpy(&p, bytes, sizeof p);
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return undo(vertex);
        }
    }
    auto& mesh = impl.meshes.editable(s);
    auto* to = mesh.layout.empty() ? reinterpret_cast<std::byte*>(mesh.positions.data()) : reinterpret_cast<std::byte*>(mesh.vertexStreams[stream].data());
    std::memcpy(to + byteOffset, patch.data(), patch.size());
    dropLevels(mesh);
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
    const MeshData& cur = s.next ? *s.next : *s.data;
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
        s.next = s.data;
        s.nextBytes = size;
        s.nextTransaction = id_;
        s.patchFromVersion = s.version;
        impl.bytes += size;
        created_.emplace_back(ReplaceMeshKind, handle.slot);
    }
    auto& mesh = impl.meshes.editable(s);
    std::memcpy(reinterpret_cast<std::byte*>(mesh.indices.data()) + byteOffset, patch.data(), patch.size());
    dropLevels(mesh);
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
    const BufferData& cur = s.next ? *s.next : *s.data;
    if (byteOffset > cur.size || patch.size() > cur.size - byteOffset)
        return Error{ErrorCode::OutOfRange, "buffer.range", "buffer update range exceeds buffer size"};
    if (patch.empty()) return {};
    const bool firstStage = !s.next;
    if (firstStage) {
        const auto size = s.data->bytes();
        if (auto error = impl.memory(size, "buffer")) return error;
        s.next = s.data;
        s.nextBytes = size;
        s.nextTransaction = id_;
        s.patchFromVersion = s.version;
        impl.bytes += size;
        created_.emplace_back(ReplaceBufferKind, handle.slot);
    }
    auto& buffer = impl.buffers.editable(s);
    if (buffer.data.empty()) buffer.data.assign(std::size_t(buffer.size), 0);
    std::memcpy(buffer.data.data() + byteOffset, patch.data(), patch.size());
    mergeRange(s.stagedBufferPatches, {byteOffset, patch.size()});
    return {};
}

Status Resources::Transaction::updateTexture(TextureHandle handle, TextureRegion r, std::span<const std::byte> pixels) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.textures, handle, "texture", id_)) return error;
    auto& s = impl.textures.slots[handle.slot];
    if (s.next && s.nextTransaction != id_)
        return Error{ErrorCode::Conflict, "texture", "texture " + s.name + " already has a staged replacement in another transaction"};
    const TextureData& cur = s.next ? *s.next : *s.data;
    const auto number = [](std::uint64_t v) { return std::to_string(v); };
    if (imageBytes(cur.format, 1, 1) != imageBytes(cur.format, 4, 4) / 16)
        return Error{ErrorCode::Unsupported, "texture.format", "a compressed texture cannot be changed in part; load it with compress: \"none\""};
    if (writtenByGpu(cur) || cur.pixels.empty())
        return Error{ErrorCode::Unsupported, "texture.usage", "passes draw into this texture; draw what changes with ctx.renderTexture and into"};
    const auto layers = cur.dimension == TextureDimension::Cube ? 6u : cur.layers;
    if (std::uint64_t(r.x) + r.width > cur.width || std::uint64_t(r.y) + r.height > cur.height || r.layer >= layers)
        return Error{ErrorCode::OutOfRange, "texture.region", number(r.width) + " x " + number(r.height) + " pixels from " + number(r.x) + ", " + number(r.y) + " of layer " + number(r.layer) +
                     " are not all inside of a texture of " + number(cur.width) + " x " + number(cur.height) + " with " + number(layers) + (layers == 1 ? " layer" : " layers")};
    const auto texel = bytesPerTexel(cur.format);
    const auto row = std::size_t(r.width) * texel;
    if (pixels.size() != row * r.height)
        return Error{ErrorCode::InvalidValue, "texture.pixels", number(r.width) + " x " + number(r.height) + " pixels have " + number(row * r.height) + " bytes, not " + number(pixels.size())};
    if (pixels.empty()) return {};
    if (!s.next) {
        const auto size = s.data->bytes();
        if (auto error = impl.memory(size, "texture")) return error;
        s.next = s.data;
        s.nextBytes = size;
        s.nextTransaction = id_;
        s.patchFromVersion = s.version;
        impl.bytes += size;
        created_.emplace_back(ReplaceTextureKind, handle.slot);
    }
    auto& t = impl.textures.editable(s);
    if (!t.mipPixels.empty()) {  // They came with the texture; from now on they follow the pixels.
        impl.bytes -= t.mipPixels.size(), s.nextBytes -= t.mipPixels.size();
        t.mipPixels.clear(), t.mipmaps = true;
    }
    auto* to = t.pixels.data() + ((std::size_t(r.layer) * t.height + r.y) * t.width + r.x) * texel;
    for (std::uint32_t y = 0; y < r.height; ++y) std::memcpy(to + std::size_t(y) * t.width * texel, pixels.data() + y * row, row);
    s.stagedRegions.push_back(r);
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

void Resources::Transaction::share(std::string name, std::optional<UniformValue> value) { shared_.insert_or_assign(std::move(name), std::move(value)); }

Status Resources::Transaction::commit() {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    for (auto& [name, value] : std::exchange(shared_, {})) {
        if (value) owner_->impl_->shared.insert_or_assign(name, std::move(*value));
        else owner_->impl_->shared.erase(name);
    }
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
