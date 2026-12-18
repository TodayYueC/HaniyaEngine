#include <haniya/render/Resources.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <optional>
#include <type_traits>
#include <utility>

namespace haniya::render {
namespace {
std::uint64_t nextRevision() {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

Bounds rangeBounds(const MeshData& mesh, std::uint32_t first, std::uint32_t count) {
    Bounds b{};
    b.low = b.high = vertexPosition(mesh, mesh.indices[first]);
    for (std::size_t i = first + 1; i < std::size_t(first) + count; ++i) {
        const auto p = vertexPosition(mesh, mesh.indices[i]);
        b.low = {std::min(b.low.x, p.x), std::min(b.low.y, p.y), std::min(b.low.z, p.z)};
        b.high = {std::max(b.high.x, p.x), std::max(b.high.y, p.y), std::max(b.high.z, p.z)};
    }
    return b;
}

void mergeRange(std::vector<ByteRange>& ranges, ByteRange added) {
    if (added.size == 0) return;
    ranges.push_back(added);
    std::sort(ranges.begin(), ranges.end(), [](const ByteRange& a, const ByteRange& b) {
        return a.offset != b.offset ? a.offset < b.offset : a.size < b.size;
    });
    std::vector<ByteRange> merged;
    merged.reserve(ranges.size());
    for (const auto& r : ranges) {
        if (!merged.empty() && r.offset <= merged.back().offset + merged.back().size) {
            const auto end = std::max(merged.back().offset + merged.back().size, r.offset + r.size);
            merged.back().size = end - merged.back().offset;
        } else {
            merged.push_back(r);
        }
    }
    ranges = std::move(merged);
}

void mergeVertexPatch(std::vector<VertexPatch>& patches, std::uint32_t stream, ByteRange added) {
    if (added.size == 0) return;
    std::vector<ByteRange> perStream;
    for (const auto& p : patches)
        if (p.stream == stream) perStream.push_back(p.range);
    mergeRange(perStream, added);
    std::erase_if(patches, [&](const VertexPatch& p) { return p.stream == stream; });
    for (const auto& r : perStream) patches.push_back({stream, r});
}

struct MeshVersion final : MeshData {
    std::vector<Bounds> ranges;
    std::vector<MeshDelta> deltas;
    explicit MeshVersion(MeshData mesh) : MeshData(std::move(mesh)) { recomputeBounds(); }
    void recomputeBounds() {
        ranges.clear();
        ranges.reserve(std::max<std::size_t>(1, submeshes.size()));
        if (submeshes.empty())
            ranges.push_back(rangeBounds(*this, 0, std::uint32_t(indices.size())));
        for (const auto& part : submeshes)
            ranges.push_back(rangeBounds(*this, part.first, part.count));
    }
};

struct BufferVersion final : BufferData {
    std::vector<BufferDelta> deltas;
    explicit BufferVersion(BufferData buffer) : BufferData(std::move(buffer)) {}
};

constexpr std::size_t maxDeltaHistory = 8;

enum Kind {
    MeshKind, TextureKind, MaterialKind, BufferKind,
    ReplaceMeshKind, ReplaceTextureKind, ReplaceMaterialKind, ReplaceBufferKind
};
enum class State { Free, Pending, Live };

template<class T>
struct StoredOf { using type = T; };
template<> struct StoredOf<MeshData> { using type = MeshVersion; };
template<> struct StoredOf<BufferData> { using type = BufferVersion; };

template<class T>
struct Store {
    struct Slot {
        using Stored = typename StoredOf<T>::type;
        std::uint32_t generation = 1;
        State state = State::Free;
        std::uint64_t transaction{}, version{};
        std::size_t bytes{}, nextBytes{};
        std::string name;
        std::shared_ptr<const Stored> data;
        std::shared_ptr<Stored> next;  // Mutable while staged inside one transaction, frozen at commit.
        std::uint64_t nextTransaction{};
        std::uint64_t patchFromVersion{};
        std::vector<VertexPatch> stagedVertexPatches;
        std::vector<ByteRange> stagedIndexPatches;
        std::vector<ByteRange> stagedBufferPatches;
    };
    std::vector<Slot> slots;
    std::vector<std::uint32_t> free;
    std::size_t live{};

    template<class H>
    const Slot* find(H h) const {
        if (!h || h.slot >= slots.size()) return nullptr;
        const auto& s = slots[h.slot];
        return s.generation == h.generation && s.state != State::Free ? &s : nullptr;
    }
    std::uint32_t reserve() {
        if (!free.empty()) {
            const auto slot = free.back();
            free.pop_back();
            return slot;
        }
        slots.emplace_back();
        return std::uint32_t(slots.size() - 1);
    }
    void clearStaged(Slot& s) {
        s.next.reset();
        s.nextBytes = 0;
        s.nextTransaction = 0;
        s.patchFromVersion = 0;
        s.stagedVertexPatches.clear();
        s.stagedIndexPatches.clear();
        s.stagedBufferPatches.clear();
    }
    void drop(std::uint32_t slot) {
        auto& s = slots[slot];
        if (s.state == State::Live) --live;
        s.state = State::Free;
        s.data.reset();
        clearStaged(s);
        s.name.clear();
        s.bytes = 0;
        // A retired generation is never reused, so stale handles can never resolve again.
        if (++s.generation != 0) free.push_back(slot);
    }
};

template<class H, class T>
Status checkHandle(const Store<T>& store, H h, const char* kind) {
    if (!h) return Error{ErrorCode::InvalidId, kind, std::string("null ") + kind + " handle"};
    const auto* s = store.find(h);
    if (!s) return Error{ErrorCode::StaleHandle, kind, std::string(kind) + " was released or never committed"};
    if (s->state != State::Live) return Error{ErrorCode::StaleHandle, kind, std::string(kind) + " is not committed yet"};
    return {};
}

bool materialUsesTexture(const MaterialData& m, TextureHandle h) {
    if (m.baseTexture == h || m.normalTexture == h || m.metallicRoughnessTexture == h ||
        m.occlusionTexture == h || m.emissiveTexture == h)
        return true;
    for (const auto& [k, tb] : m.textures) {
        (void)k;
        if (tb.texture == h) return true;
    }
    return false;
}

bool materialUsesBuffer(const MaterialData& m, BufferHandle h) {
    for (const auto& [k, bh] : m.buffers) {
        (void)k;
        if (bh == h) return true;
    }
    return false;
}
}  // namespace

struct Resources::Impl {
    const std::uint64_t id = nextRevision();
    std::uint64_t revision = id;
    Limits limits;
    Store<MeshData> meshes;
    Store<TextureData> textures;
    Store<MaterialData> materials;
    Store<BufferData> buffers;
    std::size_t bytes{}, pending{};
    std::uint64_t transactions{}, versions{};

    Status usable(TextureHandle h, std::uint64_t transaction, const char* path) const {
        if (!h) return {};
        const auto* s = textures.find(h);
        if (!s || (s->state == State::Pending && s->transaction != transaction))
            return Error{ErrorCode::StaleHandle, path, "texture was released or is not committed"};
        return {};
    }
    Status usable(BufferHandle h, std::uint64_t transaction, const char* path) const {
        if (!h) return {};
        const auto* s = buffers.find(h);
        if (!s || (s->state == State::Pending && s->transaction != transaction))
            return Error{ErrorCode::StaleHandle, path, "buffer was released or is not committed"};
        return {};
    }
    Status checkMaterialRefs(const MaterialData& data, std::uint64_t transaction) const {
        if (auto e = usable(data.baseTexture, transaction, "material.base_texture")) return e;
        if (auto e = usable(data.normalTexture, transaction, "material.normal_texture")) return e;
        if (auto e = usable(data.metallicRoughnessTexture, transaction, "material.metallic_roughness_texture")) return e;
        if (auto e = usable(data.occlusionTexture, transaction, "material.occlusion_texture")) return e;
        if (auto e = usable(data.emissiveTexture, transaction, "material.emissive_texture")) return e;
        for (const auto& [k, tb] : data.textures)
            if (auto e = usable(tb.texture, transaction, ("material.textures." + k).c_str())) return e;
        for (const auto& [k, bh] : data.buffers)
            if (auto e = usable(bh, transaction, ("material.buffers." + k).c_str())) return e;
        return {};
    }
    template<class T>
    Status room(const Store<T>& store, std::size_t size, const char* kind) const {
        if (store.slots.size() - store.free.size() >= limits.resources)
            return Error{ErrorCode::Exhausted, kind, std::string("too many ") + kind + " resources"};
        if (size > limits.bytes - std::min(limits.bytes, bytes))
            return Error{ErrorCode::Exhausted, kind, "resource budget of " + std::to_string(limits.bytes) + " bytes exceeded"};
        return {};
    }
    template<class T>
    std::uint32_t add(Store<T>& store, T data, std::string name, std::size_t size, std::uint64_t transaction,
                      bool globalVersion) {
        const auto slot = store.reserve();
        auto& s = store.slots[slot];
        s.state = State::Pending;
        s.transaction = transaction;
        s.bytes = size;
        s.name = std::move(name);
        s.data = std::make_shared<const typename Store<T>::Slot::Stored>(std::move(data));
        s.version = globalVersion ? ++versions : 1;
        bytes += size;
        ++pending;
        return slot;
    }
    template<class T>
    void finish(Store<T>& store, std::uint32_t slot, bool keep) {
        auto& s = store.slots[slot];
        --pending;
        if (keep) {
            s.state = State::Live;
            ++store.live;
        } else {
            bytes -= s.bytes;
            store.drop(slot);
        }
    }
    template<class T>
    void finishReplace(Store<T>& store, std::uint32_t slot, bool keep, std::uint64_t transaction, bool globalVersion) {
        auto& s = store.slots[slot];
        if (!s.next || s.nextTransaction != transaction) return;
        if (keep) {
            bytes -= s.bytes;
            s.bytes = s.nextBytes;
            const auto nextVer = globalVersion ? ++versions : (s.version + 1);
            if constexpr (std::is_same_v<T, MeshData>) {
                s.next->recomputeBounds();
                if (s.patchFromVersion != 0 && s.data) {
                    s.next->deltas = s.data->deltas;
                    s.next->deltas.push_back({s.patchFromVersion, nextVer,
                                              std::move(s.stagedVertexPatches), std::move(s.stagedIndexPatches)});
                    if (s.next->deltas.size() > maxDeltaHistory)
                        s.next->deltas.erase(s.next->deltas.begin());
                }
            } else if constexpr (std::is_same_v<T, BufferData>) {
                if (s.patchFromVersion != 0 && s.data) {
                    s.next->deltas = s.data->deltas;
                    s.next->deltas.push_back({s.patchFromVersion, nextVer, std::move(s.stagedBufferPatches)});
                    if (s.next->deltas.size() > maxDeltaHistory)
                        s.next->deltas.erase(s.next->deltas.begin());
                }
            }
            s.data = std::move(s.next);
            s.version = nextVer;
        } else {
            bytes -= s.nextBytes;
        }
        store.clearStaged(s);
    }
    void finish(int kind, std::uint32_t slot, bool keep, std::uint64_t transaction) {
        switch (kind) {
        case ReplaceMeshKind: finishReplace(meshes, slot, keep, transaction, true); break;
        case ReplaceTextureKind: finishReplace(textures, slot, keep, transaction, false); break;
        case ReplaceMaterialKind: finishReplace(materials, slot, keep, transaction, false); break;
        case ReplaceBufferKind: finishReplace(buffers, slot, keep, transaction, false); break;
        case MeshKind: finish(meshes, slot, keep); break;
        case TextureKind: finish(textures, slot, keep); break;
        case MaterialKind: finish(materials, slot, keep); break;
        case BufferKind: finish(buffers, slot, keep); break;
        }
    }
};

Resources::Resources(Limits limits) : impl_(std::make_unique<Impl>()) { impl_->limits = limits; }
Resources::~Resources() = default;
std::uint64_t Resources::revision() const noexcept { return impl_->revision; }
std::uint64_t Resources::id() const noexcept { return impl_->id; }
const Limits& Resources::limits() const noexcept { return impl_->limits; }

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
        old->filter != data.filter || old->wrap != data.wrap ||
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
    if (auto error = checkHandle(impl.meshes, handle, "mesh")) return error;
    auto& s = impl.meshes.slots[handle.slot];
    if (s.next) return Error{ErrorCode::Conflict, "mesh", "mesh " + s.name + " already has a staged replacement"};
    if (auto error = validate(data)) return error;
    if (vertexCount(data) > impl.limits.vertices)
        return Error{ErrorCode::Exhausted, "mesh.positions", "more than " + std::to_string(impl.limits.vertices) + " vertices"};
    const auto size = bytes(data);
    if (size > impl.limits.bytes - std::min(impl.limits.bytes, impl.bytes))
        return Error{ErrorCode::Exhausted, "mesh", "resource budget of " + std::to_string(impl.limits.bytes) + " bytes exceeded"};
    s.next = std::make_shared<MeshVersion>(std::move(data));
    s.nextBytes = size;
    s.nextTransaction = id_;
    s.patchFromVersion = 0;
    impl.bytes += size;
    created_.emplace_back(ReplaceMeshKind, handle.slot);
    return {};
}

Status Resources::Transaction::replace(TextureHandle handle, TextureData data) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.textures, handle, "texture")) return error;
    auto& s = impl.textures.slots[handle.slot];
    if (s.next) return Error{ErrorCode::Conflict, "texture", "texture " + s.name + " already has a staged replacement"};
    if (auto error = validate(data)) return error;
    data.append = {};
    const auto size = data.bytes();
    if (size > impl.limits.bytes - std::min(impl.limits.bytes, impl.bytes))
        return Error{ErrorCode::Exhausted, "texture", "resource budget of " + std::to_string(impl.limits.bytes) + " bytes exceeded"};
    s.next = std::make_shared<TextureData>(std::move(data));
    s.nextBytes = size;
    s.nextTransaction = id_;
    impl.bytes += size;
    created_.emplace_back(ReplaceTextureKind, handle.slot);
    return {};
}

Status Resources::Transaction::replace(MaterialHandle handle, MaterialData data) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.materials, handle, "material")) return error;
    auto& s = impl.materials.slots[handle.slot];
    if (s.next) return Error{ErrorCode::Conflict, "material", "material " + s.name + " already has a staged replacement"};
    if (auto error = validate(data)) return error;
    if (auto error = impl.checkMaterialRefs(data, id_)) return error;
    const auto size = bytes(data);
    if (size > impl.limits.bytes - std::min(impl.limits.bytes, impl.bytes))
        return Error{ErrorCode::Exhausted, "material", "resource budget of " + std::to_string(impl.limits.bytes) + " bytes exceeded"};
    s.next = std::make_shared<MaterialData>(std::move(data));
    s.nextBytes = size;
    s.nextTransaction = id_;
    impl.bytes += size;
    created_.emplace_back(ReplaceMaterialKind, handle.slot);
    return {};
}

Status Resources::Transaction::updateVertices(MeshHandle handle, std::uint64_t byteOffset,
                                              std::span<const std::byte> patch, std::uint32_t stream) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.meshes, handle, "mesh")) return error;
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
        if (size > impl.limits.bytes - std::min(impl.limits.bytes, impl.bytes))
            return Error{ErrorCode::Exhausted, "mesh", "resource budget of " + std::to_string(impl.limits.bytes) + " bytes exceeded"};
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
    mergeVertexPatch(s.stagedVertexPatches, stream, {byteOffset, patch.size()});
    if (firstStage) created_.emplace_back(ReplaceMeshKind, handle.slot);
    return {};
}

Status Resources::Transaction::updateIndices(MeshHandle handle, std::uint64_t byteOffset,
                                             std::span<const std::byte> patch) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.meshes, handle, "mesh")) return error;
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
        if (size > impl.limits.bytes - std::min(impl.limits.bytes, impl.bytes))
            return Error{ErrorCode::Exhausted, "mesh", "resource budget of " + std::to_string(impl.limits.bytes) + " bytes exceeded"};
        s.next = std::make_shared<MeshVersion>(static_cast<const MeshData&>(*s.data));
        s.nextBytes = size;
        s.nextTransaction = id_;
        s.patchFromVersion = s.version;
        impl.bytes += size;
        created_.emplace_back(ReplaceMeshKind, handle.slot);
    }
    std::memcpy(reinterpret_cast<std::byte*>(s.next->indices.data()) + byteOffset, patch.data(), patch.size());
    mergeRange(s.stagedIndexPatches, {byteOffset, patch.size()});
    return {};
}

Status Resources::Transaction::updateBuffer(BufferHandle handle, std::uint64_t byteOffset,
                                            std::span<const std::byte> patch) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.buffers, handle, "buffer")) return error;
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
        if (size > impl.limits.bytes - std::min(impl.limits.bytes, impl.bytes))
            return Error{ErrorCode::Exhausted, "buffer", "resource budget of " + std::to_string(impl.limits.bytes) + " bytes exceeded"};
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

namespace {
template<class T, class H>
const T* live(const Store<T>& store, H h) {
    const auto* s = store.find(h);
    return s && s->state == State::Live ? s->data.get() : nullptr;
}
}  // namespace

std::shared_ptr<const TextureData> Resources::share(TextureHandle h) const {
    const auto* s = impl_->textures.find(h);
    return s && s->state == State::Live ? s->data : nullptr;
}
std::shared_ptr<const MeshData> Resources::share(MeshHandle h) const {
    const auto* s = impl_->meshes.find(h);
    return s && s->state == State::Live ? s->data : nullptr;
}
std::shared_ptr<const BufferData> Resources::share(BufferHandle h) const {
    const auto* s = impl_->buffers.find(h);
    return s && s->state == State::Live ? s->data : nullptr;
}
std::span<const Bounds> Resources::rangeBounds(MeshHandle h) const {
    const auto* s = impl_->meshes.find(h);
    if (!s || s->state != State::Live) return {};
    return s->data->ranges;
}
std::vector<MeshDelta> Resources::meshDeltas(MeshHandle h) const {
    const auto* s = impl_->meshes.find(h);
    if (!s || s->state != State::Live) return {};
    return s->data->deltas;
}
std::vector<BufferDelta> Resources::bufferDeltas(BufferHandle h) const {
    const auto* s = impl_->buffers.find(h);
    if (!s || s->state != State::Live) return {};
    return s->data->deltas;
}

const MeshData* Resources::mesh(MeshHandle h) const { return live(impl_->meshes, h); }
const TextureData* Resources::texture(TextureHandle h) const { return live(impl_->textures, h); }
const MaterialData* Resources::material(MaterialHandle h) const { return live(impl_->materials, h); }
const BufferData* Resources::buffer(BufferHandle h) const { return live(impl_->buffers, h); }

std::string Resources::name(MeshHandle h) const { const auto* s = impl_->meshes.find(h); return s ? s->name : std::string(); }
std::string Resources::name(TextureHandle h) const { const auto* s = impl_->textures.find(h); return s ? s->name : std::string(); }
std::string Resources::name(MaterialHandle h) const { const auto* s = impl_->materials.find(h); return s ? s->name : std::string(); }
std::string Resources::name(BufferHandle h) const { const auto* s = impl_->buffers.find(h); return s ? s->name : std::string(); }

std::uint64_t Resources::version(MeshHandle h) const {
    const auto* s = impl_->meshes.find(h);
    return s && s->state == State::Live ? s->version : 0;
}
std::uint64_t Resources::version(TextureHandle h) const {
    const auto* s = impl_->textures.find(h);
    return s && s->state == State::Live ? s->version : 0;
}
std::uint64_t Resources::version(MaterialHandle h) const {
    const auto* s = impl_->materials.find(h);
    return s && s->state == State::Live ? s->version : 0;
}
std::uint64_t Resources::version(BufferHandle h) const {
    const auto* s = impl_->buffers.find(h);
    return s && s->state == State::Live ? s->version : 0;
}

Status Resources::check(MeshHandle h) const { return checkHandle(impl_->meshes, h, "mesh"); }
Status Resources::check(TextureHandle h) const { return checkHandle(impl_->textures, h, "texture"); }
Status Resources::check(MaterialHandle h) const { return checkHandle(impl_->materials, h, "material"); }
Status Resources::check(BufferHandle h) const { return checkHandle(impl_->buffers, h, "buffer"); }

bool Resources::known(MeshHandle h) const { return impl_->meshes.find(h) != nullptr; }
bool Resources::known(TextureHandle h) const { return impl_->textures.find(h) != nullptr; }
bool Resources::known(MaterialHandle h) const { return impl_->materials.find(h) != nullptr; }
bool Resources::known(BufferHandle h) const { return impl_->buffers.find(h) != nullptr; }

const MeshData* Resources::staged(MeshHandle h) const { const auto* s = impl_->meshes.find(h); return s ? s->data.get() : nullptr; }
const TextureData* Resources::staged(TextureHandle h) const { const auto* s = impl_->textures.find(h); return s ? s->data.get() : nullptr; }

Status Resources::release(MeshHandle h) {
    if (auto error = check(h)) return error;
    auto& s = impl_->meshes.slots[h.slot];
    impl_->bytes -= s.bytes + s.nextBytes;
    impl_->meshes.drop(h.slot);
    impl_->revision = nextRevision();
    return {};
}
Status Resources::release(MaterialHandle h) {
    if (auto error = check(h)) return error;
    auto& s = impl_->materials.slots[h.slot];
    impl_->bytes -= s.bytes + s.nextBytes;
    impl_->materials.drop(h.slot);
    impl_->revision = nextRevision();
    return {};
}
Status Resources::release(TextureHandle h) {
    if (auto error = check(h)) return error;
    for (const auto& s : impl_->materials.slots) {
        if (s.state == State::Free) continue;
        if ((s.data && materialUsesTexture(*s.data, h)) || (s.next && materialUsesTexture(*s.next, h)))
            return Error{ErrorCode::Conflict, "texture",
                         "texture is used by material " + (s.name.empty() ? std::string("(unnamed)") : s.name)};
    }
    auto& ts = impl_->textures.slots[h.slot];
    impl_->bytes -= ts.bytes + ts.nextBytes;
    impl_->textures.drop(h.slot);
    impl_->revision = nextRevision();
    return {};
}
Status Resources::release(BufferHandle h) {
    if (auto error = check(h)) return error;
    for (const auto& s : impl_->materials.slots) {
        if (s.state == State::Free) continue;
        if ((s.data && materialUsesBuffer(*s.data, h)) || (s.next && materialUsesBuffer(*s.next, h)))
            return Error{ErrorCode::Conflict, "buffer",
                         "buffer is used by material " + (s.name.empty() ? std::string("(unnamed)") : s.name)};
    }
    auto& bs = impl_->buffers.slots[h.slot];
    impl_->bytes -= bs.bytes + bs.nextBytes;
    impl_->buffers.drop(h.slot);
    impl_->revision = nextRevision();
    return {};
}

Stats Resources::stats() const {
    return {impl_->meshes.live, impl_->textures.live, impl_->materials.live, impl_->bytes, impl_->pending, impl_->buffers.live};
}
}
