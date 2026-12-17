#include <haniya/render/Resources.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <optional>
#include <type_traits>

namespace haniya::render {
namespace {
std::uint64_t nextRevision() {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

bool finite(Vec2 v) { return std::isfinite(v.x) && std::isfinite(v.y); }
bool finite(Vec4 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w); }
bool finite(Color c) { return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && std::isfinite(c.a); }
bool unit(float v) { return std::isfinite(v) && v >= 0 && v <= 1; }
Error invalid(std::string path, std::string message) { return Error{ErrorCode::InvalidValue, std::move(path), std::move(message)}; }
std::string at(const char* field, std::size_t i) { return std::string("mesh.") + field + "[" + std::to_string(i) + "]"; }

Bounds rangeBounds(const MeshData& mesh, std::uint32_t first, std::uint32_t count) {
    Bounds b{};
    // Validation guarantees a non-empty, in-bounds range.
    b.low = b.high = mesh.positions[mesh.indices[first]];
    for (std::size_t i = first + 1; i < std::size_t(first) + count; ++i) {
        const auto& p = mesh.positions[mesh.indices[i]];
        b.low = {std::min(b.low.x, p.x), std::min(b.low.y, p.y), std::min(b.low.z, p.z)};
        b.high = {std::max(b.high.x, p.x), std::max(b.high.y, p.y), std::max(b.high.z, p.z)};
    }
    return b;
}

struct MeshVersion final : MeshData {
    std::vector<Bounds> ranges;
    explicit MeshVersion(MeshData mesh) : MeshData(std::move(mesh)) {
        ranges.reserve(std::max<std::size_t>(1, submeshes.size()));
        if (submeshes.empty())
            ranges.push_back(rangeBounds(*this, 0, std::uint32_t(indices.size())));
        for (const auto& part : submeshes)
            ranges.push_back(rangeBounds(*this, part.first, part.count));
    }
};

enum Kind { MeshKind, TextureKind, MaterialKind, ReplaceMeshKind };
enum class State { Free, Pending, Live };

template<class T>
struct Store {
    struct Slot {
        std::uint32_t generation = 1;
        State state = State::Free;
        std::uint64_t transaction{}, version{};
        std::size_t bytes{}, nextBytes{};
        std::string name;
        using Stored = std::conditional_t<std::is_same_v<T, MeshData>, MeshVersion, T>;
        std::shared_ptr<const Stored> data, next;  // next is a staged replacement.
        std::uint64_t nextTransaction{};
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
    void drop(std::uint32_t slot) {
        auto& s = slots[slot];
        if (s.state == State::Live) --live;
        s.state = State::Free;
        s.data.reset();
        s.next.reset();
        s.name.clear();
        s.bytes = s.nextBytes = 0;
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
}

std::size_t channels(PixelFormat format) noexcept { return format == PixelFormat::RGBA8 ? 4 : 1; }

std::size_t bytes(const MeshData& m) noexcept {
    return m.positions.size() * sizeof(Vec3) + m.normals.size() * sizeof(Vec3) + m.uvs.size() * sizeof(Vec2) +
           m.colors.size() * sizeof(Color) + m.tangents.size() * sizeof(Vec4) + m.indices.size() * sizeof(std::uint32_t) +
           m.submeshes.size() * sizeof(Submesh) + std::max<std::size_t>(1, m.submeshes.size()) * sizeof(Bounds);
}

Status validate(const MeshData& m) {
    const auto n = m.positions.size();
    if (!n) return invalid("mesh.positions", "mesh has no vertices");
    if (n > 0xffffffffu) return Error{ErrorCode::OutOfRange, "mesh.positions", "too many vertices for 32-bit indices"};
    auto sized = [&](std::size_t count, const char* field) -> Status {
        if (count && count != n)
            return invalid(std::string("mesh.") + field,
                           "has " + std::to_string(count) + " entries for " + std::to_string(n) + " positions");
        return {};
    };
    for (auto [count, field] : {std::pair{m.normals.size(), "normals"}, std::pair{m.uvs.size(), "uvs"},
                                std::pair{m.colors.size(), "colors"}, std::pair{m.tangents.size(), "tangents"}})
        if (auto error = sized(count, field)) return error;
    for (std::size_t i = 0; i < n; ++i)
        if (!finite(m.positions[i])) return invalid(at("positions", i), "position is not finite");
    for (std::size_t i = 0; i < m.normals.size(); ++i) {
        const auto& v = m.normals[i];
        if (!finite(v) || base::length(v) < 1e-6f) return invalid(at("normals", i), "normal is not finite or has zero length");
    }
    for (std::size_t i = 0; i < m.uvs.size(); ++i)
        if (!finite(m.uvs[i])) return invalid(at("uvs", i), "uv is not finite");
    for (std::size_t i = 0; i < m.colors.size(); ++i)
        if (!finite(m.colors[i]) || m.colors[i].a < 0 || m.colors[i].a > 1) return invalid(at("colors", i), "color is not finite or alpha is outside 0..1");
    for (std::size_t i = 0; i < m.tangents.size(); ++i) {
        const auto& t = m.tangents[i];
        if (!finite(t) || base::length(Vec3{t.x, t.y, t.z}) < 1e-6f || (t.w != 1.f && t.w != -1.f))
            return invalid(at("tangents", i), "tangent must be finite with nonzero xyz and w in {-1, 1}");
    }
    if (m.indices.empty()) return invalid("mesh.indices", "mesh has no triangles");
    if (m.indices.size() % 3)
        return invalid("mesh.indices", std::to_string(m.indices.size()) + " indices is not a multiple of 3");
    for (std::size_t i = 0; i < m.indices.size(); ++i)
        if (m.indices[i] >= n)
            return Error{ErrorCode::OutOfRange, at("indices", i),
                         "index " + std::to_string(m.indices[i]) + " is outside " + std::to_string(n) + " vertices"};
    for (std::size_t i = 0; i < m.submeshes.size(); ++i) {
        const auto& s = m.submeshes[i];
        const auto path = at("submeshes", i);
        if (s.count == 0 || s.first % 3 || s.count % 3) return invalid(path, "range must be a non-empty multiple of 3");
        if (std::size_t(s.first) + s.count > m.indices.size()) return Error{ErrorCode::OutOfRange, path, "range is outside the indices"};
        if (s.slot >= maxSlots) return Error{ErrorCode::OutOfRange, path, "material slot must be below " + std::to_string(maxSlots)};
    }
    return {};
}

std::size_t mipBytes(std::uint32_t width, std::uint32_t height) {
    std::size_t bytes = 0;
    while (width > 1 || height > 1) {
        width = std::max(width / 2, 1u);
        height = std::max(height / 2, 1u);
        bytes += std::size_t(width) * height * 4;
    }
    return bytes;
}

Status validate(const TextureData& t) {
    if (!t.width || !t.height || t.width > 16384 || t.height > 16384)
        return Error{ErrorCode::OutOfRange, "texture.size", "width and height must be 1..16384"};
    const auto expected = std::size_t(t.width) * t.height * channels(t.format);
    if (t.pixels.size() != expected)
        return invalid("texture.pixels", "has " + std::to_string(t.pixels.size()) + " bytes, expected " + std::to_string(expected));
    if (!t.mipPixels.empty() && (t.format != PixelFormat::RGBA8 || t.filter != Filter::Linear ||
                                t.mipPixels.size() != mipBytes(t.width, t.height)))
        return invalid("texture.mips", "expected all smaller levels of a linear-filtered RGBA8 texture");
    return {};
}

Status validate(const MaterialData& m) {
    if (!finite(m.baseColor) || m.baseColor.r < 0 || m.baseColor.g < 0 || m.baseColor.b < 0 || !unit(m.baseColor.a))
        return invalid("material.base_color", "channels must be finite, color at least 0 and alpha within 0..1");
    if (!unit(m.metallic)) return Error{ErrorCode::OutOfRange, "material.metallic", "must be within 0..1"};
    if (!unit(m.roughness)) return Error{ErrorCode::OutOfRange, "material.roughness", "must be within 0..1"};
    if (!unit(m.cutoff)) return Error{ErrorCode::OutOfRange, "material.cutoff", "must be within 0..1"};
    if (m.distanceField && !m.baseTexture)
        return Error{ErrorCode::InvalidValue, "material.distance_field", "needs a base texture holding the distance field"};
    if (!finite(m.emissive) || m.emissive.x < 0 || m.emissive.y < 0 || m.emissive.z < 0)
        return invalid("material.emissive", "must be finite and not negative");
    for (float p : m.params)
        if (!std::isfinite(p)) return invalid("material.params", "must be finite");
    if (m.shader.size() > 64) return invalid("material.shader", "name is longer than 64 characters");
    return {};
}

Bounds bounds(const MeshData& m) {
    Bounds b{};
    if (m.positions.empty()) return b;
    b.low = b.high = m.positions.front();
    for (const auto& p : m.positions) {
        b.low = {std::min(b.low.x, p.x), std::min(b.low.y, p.y), std::min(b.low.z, p.z)};
        b.high = {std::max(b.high.x, p.x), std::max(b.high.y, p.y), std::max(b.high.z, p.z)};
    }
    return b;
}

Status computeNormals(MeshData& m) {
    std::vector<Vec3> sum(m.positions.size());
    for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        const auto a = m.indices[i], b = m.indices[i + 1], c = m.indices[i + 2];
        if (a >= sum.size() || b >= sum.size() || c >= sum.size())
            return Error{ErrorCode::OutOfRange, at("indices", i), "index is outside the vertices"};
        const auto n = base::cross(m.positions[b] - m.positions[a], m.positions[c] - m.positions[a]);
        for (auto v : {a, b, c}) sum[v] = sum[v] + n;
    }
    m.normals.resize(m.positions.size());
    for (std::size_t i = 0; i < sum.size(); ++i) {
        const float l = base::length(sum[i]);
        m.normals[i] = l > 1e-12f && std::isfinite(l) ? sum[i] * (1 / l) : Vec3{0, 1, 0};
    }
    return {};
}

struct Resources::Impl {
    const std::uint64_t id = nextRevision();
    std::uint64_t revision = id;
    Limits limits;
    Store<MeshData> meshes;
    Store<TextureData> textures;
    Store<MaterialData> materials;
    std::size_t bytes{}, pending{};
    std::uint64_t transactions{}, versions{};

    // Textures are usable if live, or pending in the same transaction.
    Status usable(TextureHandle h, std::uint64_t transaction, const char* path) const {
        if (!h) return {};
        const auto* s = textures.find(h);
        if (!s || (s->state == State::Pending && s->transaction != transaction))
            return Error{ErrorCode::StaleHandle, path, "texture was released or is not committed"};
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
    std::uint32_t add(Store<T>& store, T data, std::string name, std::size_t size, std::uint64_t transaction) {
        const auto slot = store.reserve();
        auto& s = store.slots[slot];
        s.state = State::Pending;
        s.transaction = transaction;
        s.bytes = size;
        s.name = std::move(name);
        s.data = std::make_shared<const typename Store<T>::Slot::Stored>(std::move(data));
        s.version = ++versions;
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
    void finishReplace(std::uint32_t slot, bool keep, std::uint64_t transaction) {
        auto& s = meshes.slots[slot];
        // The mesh may have been released, and its slot reused, while the replacement was staged.
        if (!s.next || s.nextTransaction != transaction) return;
        if (keep) {
            bytes -= s.bytes;
            s.bytes = s.nextBytes;
            s.data = std::move(s.next);
            s.version = ++versions;
        } else {
            bytes -= s.nextBytes;
        }
        s.next.reset();
        s.nextBytes = 0;
    }
    void finish(int kind, std::uint32_t slot, bool keep, std::uint64_t transaction) {
        if (kind == ReplaceMeshKind) finishReplace(slot, keep, transaction);
        else if (kind == MeshKind) finish(meshes, slot, keep);
        else if (kind == TextureKind) finish(textures, slot, keep);
        else finish(materials, slot, keep);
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
    if (data.positions.size() > impl.limits.vertices)
        return Error{ErrorCode::Exhausted, "mesh.positions", "more than " + std::to_string(impl.limits.vertices) + " vertices"};
    const auto size = bytes(data);
    if (auto error = impl.room(impl.meshes, size, "mesh")) return *error;
    const auto slot = impl.add(impl.meshes, std::move(data), std::move(name), size, id_);
    created_.emplace_back(MeshKind, slot);
    return MeshHandle{slot, impl.meshes.slots[slot].generation};
}

// A shared font library can be cleaned between updates by another Labels instance.
// Never trust a dirty rectangle that misses changed pixels or overwrites existing ink.
static bool atlasAppend(const TextureData* old, const TextureData& data) {
    const auto& a = data.append;
    if (!old || old->width != data.width || old->height != data.height ||
        old->format != PixelFormat::R8 || data.format != PixelFormat::R8 || old->srgb || data.srgb ||
        old->filter != data.filter || old->wrap != data.wrap ||
        a.x0 >= a.x1 || a.y0 >= a.y1 || a.x1 > data.width || a.y1 > data.height ||
        (a.x1 - a.x0 == data.width && a.y1 - a.y0 == data.height))
        return false;
    const auto* before = old->pixels.data();
    const auto* after = data.pixels.data();
    std::size_t start = 0;
    for (auto y = a.y0; y < a.y1; ++y) {
        const std::size_t row = std::size_t{y} * data.width;
        if (!std::equal(before + start, before + row + a.x0, after + start))
            return false;
        for (auto i = row + a.x0; i < row + a.x1; ++i)
            if (before[i] && before[i] != after[i])
                return false;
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
    const auto slot = impl.add(impl.textures, std::move(data), std::move(name), size, id_);
    created_.emplace_back(TextureKind, slot);
    return TextureHandle{slot, impl.textures.slots[slot].generation};
}

Result<MaterialHandle> Resources::Transaction::material(MaterialData data, std::string name) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = validate(data)) return *error;
    if (auto error = impl.usable(data.baseTexture, id_, "material.base_texture")) return *error;
    if (auto error = impl.usable(data.normalTexture, id_, "material.normal_texture")) return *error;
    if (auto error = impl.room(impl.materials, sizeof(MaterialData), "material")) return *error;
    const auto slot = impl.add(impl.materials, std::move(data), std::move(name), sizeof(MaterialData), id_);
    created_.emplace_back(MaterialKind, slot);
    return MaterialHandle{slot, impl.materials.slots[slot].generation};
}

Status Resources::Transaction::replace(MeshHandle handle, MeshData data) {
    if (!owner_) return Error{ErrorCode::Locked, "resources", "transaction already finished"};
    auto& impl = *owner_->impl_;
    if (auto error = checkHandle(impl.meshes, handle, "mesh")) return error;
    auto& s = impl.meshes.slots[handle.slot];
    if (s.next) return Error{ErrorCode::Conflict, "mesh", "mesh " + s.name + " already has a staged replacement"};
    if (auto error = validate(data)) return error;
    if (data.positions.size() > impl.limits.vertices)
        return Error{ErrorCode::Exhausted, "mesh.positions", "more than " + std::to_string(impl.limits.vertices) + " vertices"};
    const auto size = bytes(data);
    if (size > impl.limits.bytes - std::min(impl.limits.bytes, impl.bytes))
        return Error{ErrorCode::Exhausted, "mesh", "resource budget of " + std::to_string(impl.limits.bytes) + " bytes exceeded"};
    s.next = std::make_shared<const MeshVersion>(std::move(data));
    s.nextBytes = size;
    s.nextTransaction = id_;
    impl.bytes += size;
    created_.emplace_back(ReplaceMeshKind, handle.slot);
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
    // Newest first, so a material goes before the texture it uses.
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
}

std::shared_ptr<const TextureData> Resources::share(TextureHandle h) const {
    const auto* s = impl_->textures.find(h);
    return s && s->state == State::Live ? s->data : nullptr;
}

std::shared_ptr<const MeshData> Resources::share(MeshHandle h) const {
    const auto* s = impl_->meshes.find(h);
    return s && s->state == State::Live ? s->data : nullptr;
}

std::span<const Bounds> Resources::rangeBounds(MeshHandle h) const {
    const auto* s = impl_->meshes.find(h);
    if (!s || s->state != State::Live) return {};
    return s->data->ranges;
}

const MeshData* Resources::mesh(MeshHandle h) const { return live(impl_->meshes, h); }
const TextureData* Resources::texture(TextureHandle h) const { return live(impl_->textures, h); }
const MaterialData* Resources::material(MaterialHandle h) const { return live(impl_->materials, h); }
std::string Resources::name(MeshHandle h) const {
    const auto* s = impl_->meshes.find(h);
    return s ? s->name : std::string();
}
std::string Resources::name(MaterialHandle h) const {
    const auto* s = impl_->materials.find(h);
    return s ? s->name : std::string();
}
std::uint64_t Resources::version(MeshHandle h) const {
    const auto* s = impl_->meshes.find(h);
    return s && s->state == State::Live ? s->version : 0;
}
Status Resources::check(MeshHandle h) const { return checkHandle(impl_->meshes, h, "mesh"); }
Status Resources::check(TextureHandle h) const { return checkHandle(impl_->textures, h, "texture"); }
Status Resources::check(MaterialHandle h) const { return checkHandle(impl_->materials, h, "material"); }

bool Resources::known(MeshHandle h) const { return impl_->meshes.find(h) != nullptr; }
bool Resources::known(TextureHandle h) const { return impl_->textures.find(h) != nullptr; }
bool Resources::known(MaterialHandle h) const { return impl_->materials.find(h) != nullptr; }
const MeshData* Resources::staged(MeshHandle h) const {
    const auto* s = impl_->meshes.find(h);
    return s ? s->data.get() : nullptr;
}
const TextureData* Resources::staged(TextureHandle h) const {
    const auto* s = impl_->textures.find(h);
    return s ? s->data.get() : nullptr;
}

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
    impl_->bytes -= impl_->materials.slots[h.slot].bytes;
    impl_->materials.drop(h.slot);
    impl_->revision = nextRevision();
    return {};
}
Status Resources::release(TextureHandle h) {
    if (auto error = check(h)) return error;
    for (const auto& s : impl_->materials.slots)
        if (s.state != State::Free && (s.data->baseTexture == h || s.data->normalTexture == h))
            return Error{ErrorCode::Conflict, "texture", "texture is used by material " + (s.name.empty() ? std::string("(unnamed)") : s.name)};
    impl_->bytes -= impl_->textures.slots[h.slot].bytes;
    impl_->textures.drop(h.slot);
    impl_->revision = nextRevision();
    return {};
}

Stats Resources::stats() const {
    return {impl_->meshes.live, impl_->textures.live, impl_->materials.live, impl_->bytes, impl_->pending};
}
}
