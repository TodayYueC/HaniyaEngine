#pragma once
// Private storage shared by Resources.cpp and ResourceTransaction.cpp.
#include "Twins.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <utility>

namespace haniya::render {
namespace detail {
inline std::uint64_t nextRevision() {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

inline Bounds rangeBounds(const MeshData& mesh, std::uint32_t first, std::uint32_t count) {
    Bounds b{};
    b.low = b.high = vertexPosition(mesh, mesh.indices[first]);
    for (std::size_t i = first + 1; i < std::size_t(first) + count; ++i) {
        const auto p = vertexPosition(mesh, mesh.indices[i]);
        b.low = {std::min(b.low.x, p.x), std::min(b.low.y, p.y), std::min(b.low.z, p.z)};
        b.high = {std::max(b.high.x, p.x), std::max(b.high.y, p.y), std::max(b.high.z, p.z)};
    }
    return b;
}

inline void mergeRange(std::vector<ByteRange>& ranges, ByteRange added) {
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

inline void mergeVertexPatch(std::vector<VertexPatch>& patches, std::uint32_t stream, ByteRange added) {
    if (added.size == 0) return;
    std::vector<ByteRange> perStream;
    for (const auto& p : patches)
        if (p.stream == stream) perStream.push_back(p.range);
    mergeRange(perStream, added);
    std::erase_if(patches, [&](const VertexPatch& p) { return p.stream == stream; });
    for (const auto& r : perStream) patches.push_back({stream, r});
}

// Bounds of what each bind of the skin moves in a range of indices.
inline std::vector<std::pair<std::uint32_t, Bounds>> bindBounds(const MeshData& mesh, std::uint32_t first, std::uint32_t count) {
    std::vector<std::optional<Bounds>> each(mesh.skin.binds.size());
    std::vector<bool> seen(vertexCount(mesh));
    for (std::size_t i = first; i < std::size_t(first) + count; ++i) {
        const auto v = mesh.indices[i];
        if (seen[v]) continue;
        seen[v] = true;
        const auto p = vertexPosition(mesh, v);
        for (auto at = std::size_t(v) * mesh.skin.perVertex, end = at + mesh.skin.perVertex; at < end; ++at) {
            if (!(mesh.skin.weights[at] > 0)) continue;
            auto& b = each[mesh.skin.joints[at]];
            if (!b) b = Bounds{p, p};
            b->low = {std::min(b->low.x, p.x), std::min(b->low.y, p.y), std::min(b->low.z, p.z)};
            b->high = {std::max(b->high.x, p.x), std::max(b->high.y, p.y), std::max(b->high.z, p.z)};
        }
    }
    std::vector<std::pair<std::uint32_t, Bounds>> out;
    for (std::uint32_t i = 0; i < each.size(); ++i)
        if (each[i]) out.emplace_back(i, *each[i]);
    return out;
}

inline std::shared_ptr<const MeshMeasures> measuresOf(const MeshData& mesh) {
    MeshMeasures measures;
    auto& out = measures.parts;
    out.reserve(std::max<std::size_t>(1, mesh.submeshes.size()));
    if (mesh.submeshes.empty()) out.push_back(rangeBounds(mesh, 0, std::uint32_t(mesh.indices.size())));
    for (const auto& part : mesh.submeshes) out.push_back(rangeBounds(mesh, part.first, part.count));
    if (!mesh.skin.empty()) {
        if (mesh.submeshes.empty()) measures.binds.push_back(bindBounds(mesh, 0, std::uint32_t(mesh.indices.size())));
        for (const auto& part : mesh.submeshes) measures.binds.push_back(bindBounds(mesh, part.first, part.count));
    }
    for (const auto& morph : mesh.morphs) {
        auto& most = measures.morphs.emplace_back();
        for (const auto& p : morph.positions) most = {std::max(most.x, std::abs(p.x)), std::max(most.y, std::abs(p.y)), std::max(most.z, std::abs(p.z))};
    }
    return std::make_shared<const MeshMeasures>(std::move(measures));
}
inline void dropLevels(MeshData& mesh) {  // They no longer look like the mesh.
    mesh.levels.clear();
    mesh.clusters.clear();
    mesh.levelIndices.clear();
}

constexpr std::size_t maxDeltaHistory = 8;
template<class Delta> void remember(std::vector<Delta>& deltas, Delta added) {
    deltas.push_back(std::move(added));
    if (deltas.size() > maxDeltaHistory) deltas.erase(deltas.begin());
}

enum Kind {
    MeshKind, TextureKind, MaterialKind, BufferKind,
    ReplaceMeshKind, ReplaceTextureKind, ReplaceMaterialKind, ReplaceBufferKind,
    ReleaseMeshKind, ReleaseTextureKind, ReleaseMaterialKind, ReleaseBufferKind
};
enum class State { Free, Pending, Live };

// What belongs to the data of a slot besides it, for the data itself may be shared.
template<class T> struct Beside {};
template<> struct Beside<MeshData> {
    std::shared_ptr<const MeshMeasures> measures;
    std::vector<MeshDelta> deltas;
};
template<> struct Beside<BufferData> { std::vector<BufferDelta> deltas; };
template<> struct Beside<TextureData> { std::vector<TextureDelta> deltas; };

template<class T>
struct Store {
    struct Slot {
        std::uint32_t generation = 1;
        State state = State::Free;
        bool releasing{};  // The owner let go; freed once nothing refers to it.
        bool marked{};     // Found in use by the current sweep.
        std::uint64_t transaction{}, version{};
        std::size_t bytes{}, nextBytes{};
        std::string name;
        std::shared_ptr<const T> data;
        Beside<T> beside;
        std::shared_ptr<const T> next;  // Staged inside one transaction.
        std::shared_ptr<T> own;         // `next` while patches change it: a copy that nothing else holds.
        std::shared_ptr<const MeshMeasures> nextMeasures;  // Of meshes, when they are known already.
        std::uint64_t nextTransaction{};
        std::uint64_t patchFromVersion{};
        std::vector<VertexPatch> stagedVertexPatches;
        std::vector<ByteRange> stagedIndexPatches;
        std::vector<ByteRange> stagedBufferPatches;
        std::vector<TextureRegion> stagedRegions;
    };
    std::vector<Slot> slots;
    Twins<T> twins;  // Only of meshes and textures.
    std::vector<std::uint32_t> free;
    std::size_t live{};
    std::vector<std::uint32_t> releasing;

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
    // Of a slot with `next`.
    static T& editable(Slot& s) {
        if (!s.own) {
            s.own = std::make_shared<T>(*s.next);
            s.next = s.own;
            s.nextMeasures.reset();
        }
        return *s.own;
    }
    void clearStaged(Slot& s) {
        s.next.reset();
        s.own.reset();
        s.nextMeasures.reset();
        s.nextBytes = 0;
        s.nextTransaction = 0;
        s.patchFromVersion = 0;
        s.stagedVertexPatches.clear();
        s.stagedIndexPatches.clear();
        s.stagedBufferPatches.clear();
        s.stagedRegions.clear();
    }
    void drop(std::uint32_t slot) {
        auto& s = slots[slot];
        if (s.state == State::Live) --live;
        s.state = State::Free;
        s.releasing = s.marked = false;
        s.data.reset();
        s.beside = {};
        clearStaged(s);
        s.name.clear();
        s.bytes = 0;
        // A retired generation is never reused, so stale handles can never resolve again.
        if (++s.generation != 0) free.push_back(slot);
    }
};

// What a transaction made itself counts as well, given its number.
template<class H, class T>
Status checkHandle(const Store<T>& store, H h, const char* kind, std::uint64_t transaction = 0) {
    if (!h) return Error{ErrorCode::InvalidId, kind, std::string("null ") + kind + " handle"};
    const auto* s = store.find(h);
    if (!s) return Error{ErrorCode::StaleHandle, kind, std::string(kind) + " was released or never committed"};
    if (s->state != State::Live && s->transaction != transaction) return Error{ErrorCode::StaleHandle, kind, std::string(kind) + " is not committed yet"};
    return {};
}

inline std::string sizeText(std::size_t bytes) {
    if (bytes < (std::size_t(1) << 20)) return std::to_string(bytes) + " bytes";
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f MiB", double(bytes) / double(1 << 20));
    return text;
}

inline bool materialUsesTexture(const MaterialData& m, TextureHandle h) {
    for (std::size_t i = 0; i < materialTextureCount; ++i)
        if (m.texture(MaterialTexture(i)) == h) return true;
    for (const auto& [k, tb] : m.textures) {
        (void)k;
        if (tb.texture == h) return true;
    }
    return false;
}

inline bool materialUsesBuffer(const MaterialData& m, BufferHandle h) {
    for (const auto& [k, bh] : m.buffers) {
        (void)k;
        if (bh == h) return true;
    }
    return false;
}
}  // namespace detail
using namespace detail;

struct Resources::Impl {
    const std::uint64_t id = nextRevision();
    std::uint64_t revision = id;
    Limits limits;
    Store<MeshData> meshes;
    Store<TextureData> textures;
    Store<MaterialData> materials;
    Store<BufferData> buffers;
    std::map<std::string, UniformValue> shared;
    std::size_t bytes{}, pending{};
    std::uint64_t transactions{}, versions{};

    Status usable(TextureHandle h, std::uint64_t transaction, const char* path) const {
        if (!h) return {};
        const auto* s = textures.find(h);
        if (!s || s->releasing || (s->state == State::Pending && s->transaction != transaction))
            return Error{ErrorCode::StaleHandle, path, "texture was released or is not committed"};
        return {};
    }
    Status usable(BufferHandle h, std::uint64_t transaction, const char* path) const {
        if (!h) return {};
        const auto* s = buffers.find(h);
        if (!s || s->releasing || (s->state == State::Pending && s->transaction != transaction))
            return Error{ErrorCode::StaleHandle, path, "buffer was released or is not committed"};
        return {};
    }
    Status checkMaterialRefs(const MaterialData& data, std::uint64_t transaction) const {
        static constexpr const char* paths[materialTextureCount] = {
            "material.base_texture", "material.normal_texture", "material.metallic_roughness_texture",
            "material.occlusion_texture", "material.emissive_texture", "material.specular_texture",
            "material.specular_color_texture", "material.clearcoat_texture", "material.clearcoat_roughness_texture",
            "material.clearcoat_normal_texture", "material.sheen_color_texture", "material.sheen_roughness_texture",
            "material.anisotropy_texture", "material.iridescence_texture", "material.iridescence_thickness_texture"};
        for (std::size_t i = 0; i < materialTextureCount; ++i)
            if (auto e = usable(data.texture(MaterialTexture(i)), transaction, paths[i])) return e;
        for (const auto& [k, tb] : data.textures)
            if (auto e = usable(tb.texture, transaction, ("material.textures." + k).c_str())) return e;
        for (const auto& [k, bh] : data.buffers)
            if (auto e = usable(bh, transaction, ("material.buffers." + k).c_str())) return e;
        return {};
    }
    Status memory(std::size_t size, const char* kind) const {
        if (size <= limits.bytes - std::min(limits.bytes, bytes)) return {};
        return Error{ErrorCode::Exhausted, kind,
                     "resource memory budget exceeded: limit " + sizeText(limits.bytes) + ", in use " + sizeText(bytes) +
                         ", this " + kind + " needs " + sizeText(size) +
                         "; release unused resources or raise limits.resourceMemoryMiB in project.haniya"};
    }
    Status vertices(const MeshData& mesh) const {
        if (vertexCount(mesh) <= limits.vertices) return {};
        return Error{ErrorCode::Exhausted, "mesh.positions", "more than " + std::to_string(limits.vertices) + " vertices"};
    }
    Status fits(const TextureData& t) const {
        const auto side = t.dimension == TextureDimension::Cube ? limits.cubeSize : t.dimension == TextureDimension::Tex3D ? limits.volumeSize : limits.textureSize;
        if (t.width > side || t.height > side)
            return Error{ErrorCode::OutOfRange, "texture.size",
                         std::to_string(t.width) + "x" + std::to_string(t.height) + " exceeds the " + std::to_string(side) +
                             " pixels per side this graphics device supports"};
        if (t.dimension == TextureDimension::Tex3D && t.layers > side)
            return Error{ErrorCode::OutOfRange, "texture.depth", std::to_string(t.layers) + " exceeds the " + std::to_string(side) + " texels per side this graphics device supports"};
        if (t.dimension == TextureDimension::Tex2DArray && t.layers > limits.textureLayers)
            return Error{ErrorCode::OutOfRange, "texture.layers",
                         std::to_string(t.layers) + " exceeds the " + std::to_string(limits.textureLayers) +
                             " array layers this graphics device supports"};
        return {};
    }
    template<class T>
    Status room(const Store<T>& store, std::size_t size, const char* kind) const {
        if (store.slots.size() - store.free.size() >= limits.resources)
            return Error{ErrorCode::Exhausted, kind, std::string("too many ") + kind + " resources"};
        if (auto error = memory(size, kind)) return error;
        return {};
    }
    template<class T>
    std::uint32_t add(Store<T>& store, std::shared_ptr<const T> data, std::string name, std::size_t size, std::uint64_t transaction,
                      bool globalVersion, std::uint64_t sample = 0) {
        const auto slot = store.reserve();
        auto& s = store.slots[slot];
        s.state = State::Pending;
        s.transaction = transaction;
        s.bytes = size;
        s.name = std::move(name);
        s.data = std::move(data);
        if constexpr (std::is_same_v<T, MeshData> || std::is_same_v<T, TextureData>)
            if (limits.shareEqual) s.data = store.twins.of(std::move(s.data), sample);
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
                s.beside.measures = s.nextMeasures ? std::move(s.nextMeasures) : measuresOf(*s.next);
                if (s.patchFromVersion != 0) remember(s.beside.deltas, {s.patchFromVersion, nextVer, std::move(s.stagedVertexPatches), std::move(s.stagedIndexPatches)});
                else s.beside.deltas.clear();
            } else if constexpr (std::is_same_v<T, BufferData>) {
                if (s.patchFromVersion != 0) remember(s.beside.deltas, {s.patchFromVersion, nextVer, std::move(s.stagedBufferPatches)});
                else s.beside.deltas.clear();
            } else if constexpr (std::is_same_v<T, TextureData>) {
                if (s.patchFromVersion != 0) remember(s.beside.deltas, {s.patchFromVersion, nextVer, std::move(s.stagedRegions)});
                else s.beside.deltas.clear();
            }
            s.data = std::move(s.next);
            s.own.reset();
            s.version = nextVer;
        } else {
            bytes -= s.nextBytes;
        }
        store.clearStaged(s);
    }
    // Marked while the transaction is open so a second release or a new use is refused.
    template<class T, class H>
    Status stageRelease(Store<T>& store, H h, std::uint64_t transaction, const char* kind) {
        const auto* found = store.find(h);
        if (!found || found->releasing || (found->state == State::Pending && found->transaction != transaction))
            return Error{ErrorCode::StaleHandle, kind, std::string(kind) + " was already released or never committed"};
        store.slots[h.slot].releasing = true;
        return {};
    }
    template<class T>
    void finishRelease(Store<T>& store, std::uint32_t slot, bool keep) {
        auto& s = store.slots[slot];
        if (!keep) s.releasing = false;
        else if (s.releasing) store.releasing.push_back(slot);  // Else its engine-side owner freed it meanwhile.
    }
    // For engine-side owners. The slot may be in use again before the next sweep, so it leaves the
    // list now: listed twice, the second visit would free a resource that the first one found in use.
    template<class T>
    void freeNow(Store<T>& store, std::uint32_t slot) {
        std::erase(store.releasing, slot);
        bytes -= store.slots[slot].bytes + store.slots[slot].nextBytes;
        store.drop(slot);
    }
    template<class T>
    std::size_t sweep(Store<T>& store) {
        std::size_t freed = 0;
        std::erase_if(store.releasing, [&](std::uint32_t slot) {
            auto& s = store.slots[slot];
            if (std::exchange(s.marked, false)) return false;
            bytes -= s.bytes + s.nextBytes;
            store.drop(slot);
            ++freed;
            return true;
        });
        return freed;
    }
    void finish(int kind, std::uint32_t slot, bool keep, std::uint64_t transaction) {
        switch (kind) {
        case ReplaceMeshKind: finishReplace(meshes, slot, keep, transaction, true); break;
        case ReplaceTextureKind: finishReplace(textures, slot, keep, transaction, false); break;
        case ReplaceMaterialKind: finishReplace(materials, slot, keep, transaction, false); break;
        case ReplaceBufferKind: finishReplace(buffers, slot, keep, transaction, false); break;
        case ReleaseMeshKind: finishRelease(meshes, slot, keep); break;
        case ReleaseTextureKind: finishRelease(textures, slot, keep); break;
        case ReleaseMaterialKind: finishRelease(materials, slot, keep); break;
        case ReleaseBufferKind: finishRelease(buffers, slot, keep); break;
        case MeshKind: finish(meshes, slot, keep); break;
        case TextureKind: finish(textures, slot, keep); break;
        case MaterialKind: finish(materials, slot, keep); break;
        case BufferKind: finish(buffers, slot, keep); break;
        }
    }
};

}
