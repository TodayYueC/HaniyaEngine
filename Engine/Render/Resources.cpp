#include "ResourceStore.hpp"

namespace haniya::render {
Resources::Resources(Limits limits) : impl_(std::make_unique<Impl>()) { impl_->limits = limits; }
Resources::~Resources() = default;
std::uint64_t Resources::revision() const noexcept { return impl_->revision; }
std::uint64_t Resources::id() const noexcept { return impl_->id; }
const Limits& Resources::limits() const noexcept { return impl_->limits; }
void Resources::setLimits(const Limits& limits) noexcept { impl_->limits = limits; }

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

bool Resources::usable(MeshHandle h) const { const auto* s = impl_->meshes.find(h); return s && !s->releasing; }
bool Resources::usable(TextureHandle h) const { const auto* s = impl_->textures.find(h); return s && !s->releasing; }
bool Resources::usable(MaterialHandle h) const { const auto* s = impl_->materials.find(h); return s && !s->releasing; }
bool Resources::usable(BufferHandle h) const { const auto* s = impl_->buffers.find(h); return s && !s->releasing; }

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

bool Resources::releasing() const noexcept {
    return !impl_->meshes.releasing.empty() || !impl_->materials.releasing.empty() ||
           !impl_->textures.releasing.empty() || !impl_->buffers.releasing.empty();
}

namespace {
template<class T, class H>
void mark(Store<T>& store, H h) {
    if (const auto* s = store.find(h); s && s->releasing) store.slots[h.slot].marked = true;
}
}  // namespace
void Resources::Marker::use(MeshHandle h) { mark(owner_.impl_->meshes, h); }
void Resources::Marker::use(MaterialHandle h) { mark(owner_.impl_->materials, h); }
void Resources::Marker::use(TextureHandle h) { mark(owner_.impl_->textures, h); }
void Resources::Marker::use(BufferHandle h) { mark(owner_.impl_->buffers, h); }

std::size_t Resources::sweep(const std::function<void(Marker&)>& visitUses) {
    if (!releasing()) return 0;
    Marker marker(*this);
    visitUses(marker);
    // Materials go first so the textures and buffers only they used can follow in the same sweep.
    std::size_t freed = impl_->sweep(impl_->meshes) + impl_->sweep(impl_->materials);
    if (!impl_->textures.releasing.empty() || !impl_->buffers.releasing.empty()) {
        const auto visit = [&](const MaterialData& m) {
            for (const auto h : {m.baseTexture, m.normalTexture, m.metallicRoughnessTexture, m.occlusionTexture, m.emissiveTexture})
                marker.use(h);
            for (const auto& [name, binding] : m.textures) marker.use(binding.texture);
            for (const auto& [name, buffer] : m.buffers) marker.use(buffer);
        };
        for (const auto& s : impl_->materials.slots) {
            if (s.state == State::Free) continue;
            if (s.data) visit(*s.data);
            if (s.next) visit(*s.next);
        }
        freed += impl_->sweep(impl_->textures) + impl_->sweep(impl_->buffers);
    }
    if (freed) impl_->revision = nextRevision();
    return freed;
}

Stats Resources::stats() const {
    return {impl_->meshes.live, impl_->textures.live, impl_->materials.live, impl_->bytes, impl_->pending, impl_->buffers.live,
            impl_->meshes.releasing.size() + impl_->materials.releasing.size() + impl_->textures.releasing.size() +
                impl_->buffers.releasing.size()};
}
}
