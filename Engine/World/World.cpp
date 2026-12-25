#include <haniya/world/World.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>

namespace haniya::world {
namespace detail {
std::uint32_t nextComponentType() noexcept {
    static std::atomic<std::uint32_t> next{0};
    return next.fetch_add(1, std::memory_order_relaxed);
}
}

namespace {
std::atomic<std::uint64_t> nextWorld{1};

std::string describe(EntityHandle h) {
    return "world " + std::to_string(h.world) + " slot " + std::to_string(h.slot) +
           " generation " + std::to_string(h.generation);
}

bool validTransform(const Transform& t) { return t.valid(); }
}

bool Transform::valid() const noexcept {
    return base::finite(position) && base::finite(scale) && base::finite(rotation) &&
           std::abs(base::norm(rotation) - 1) <= 1e-4f;
}

Affine Transform::matrix() const noexcept {
    const auto [x, y, z, w] = rotation;
    Affine m;
    m.axis = {Vec3{1 - 2*(y*y + z*z), 2*(x*y + w*z), 2*(x*z - w*y)} * scale.x,
              Vec3{2*(x*y - w*z), 1 - 2*(x*x + z*z), 2*(y*z + w*x)} * scale.y,
              Vec3{2*(x*z + w*y), 2*(y*z - w*x), 1 - 2*(x*x + y*y)} * scale.z};
    m.origin = position;
    return m;
}

std::optional<Transform> Transform::decompose(const Affine& m) noexcept {
    if (!m.finite()) return {};
    Transform t;
    t.position = m.origin;
    std::array<float,3> s{base::length(m.axis[0]), base::length(m.axis[1]), base::length(m.axis[2])};
    for (auto v : s)
        if (!(v > 1e-12f)) return {};
    if (m.determinant() < 0) s[0] = -s[0];
    const std::array<Vec3,3> r{m.axis[0] * (1/s[0]), m.axis[1] * (1/s[1]), m.axis[2] * (1/s[2])};
    constexpr float shear = 1e-4f;
    if (std::abs(dot(r[0], r[1])) > shear || std::abs(dot(r[1], r[2])) > shear || std::abs(dot(r[0], r[2])) > shear)
        return {};
    // r[c] is column c. Shepperd's method on the rotation matrix.
    const float m00 = r[0].x, m11 = r[1].y, m22 = r[2].z, trace = m00 + m11 + m22;
    Quat q;
    if (trace > 0) {
        const float k = std::sqrt(trace + 1) * 2;
        q = {(r[1].z - r[2].y)/k, (r[2].x - r[0].z)/k, (r[0].y - r[1].x)/k, k/4};
    } else if (m00 > m11 && m00 > m22) {
        const float k = std::sqrt(1 + m00 - m11 - m22) * 2;
        q = {k/4, (r[1].x + r[0].y)/k, (r[2].x + r[0].z)/k, (r[1].z - r[2].y)/k};
    } else if (m11 > m22) {
        const float k = std::sqrt(1 + m11 - m00 - m22) * 2;
        q = {(r[1].x + r[0].y)/k, k/4, (r[2].y + r[1].z)/k, (r[2].x - r[0].z)/k};
    } else {
        const float k = std::sqrt(1 + m22 - m00 - m11) * 2;
        q = {(r[2].x + r[0].z)/k, (r[2].y + r[1].z)/k, k/4, (r[0].y - r[1].x)/k};
    }
    const float n = base::norm(q);
    if (!(n > 0) || !std::isfinite(n)) return {};
    const float sign = q.w < 0 ? -1.f : 1.f;  // Canonical hemisphere keeps round trips stable.
    t.rotation = {q.x*sign/n, q.y*sign/n, q.z*sign/n, q.w*sign/n};
    t.scale = {s[0], s[1], s[2]};
    return t;
}

World::World(Limits limits) : id_(nextWorld.fetch_add(1, std::memory_order_relaxed)), limits_(limits) {
    auto error = registerComponent<Transform>("core.Transform");
    (void)error;
    transforms_ = poolOf<Transform>();
}

World::~World() = default;

Status World::check(EntityHandle h, std::string_view path) const {
    if (!h.valid()) return Error{ErrorCode::InvalidId, std::string(path), "null entity handle"};
    if (h.world != id_)
        return Error{ErrorCode::ForeignHandle, std::string(path),
                     describe(h) + " belongs to another world than " + std::to_string(id_)};
    if (h.slot >= slots_.size() || !slots_[h.slot].alive || slots_[h.slot].generation != h.generation)
        return Error{ErrorCode::StaleHandle, std::string(path), describe(h) + " is no longer alive"};
    return {};
}

Status World::structural(std::string_view operation) const {
    if (borrows_)
        return Error{ErrorCode::Locked, std::string(operation),
                     "structural change while a query is running; queue it until the query returns"};
    return {};
}

void World::hashEntities(base::Hasher& h) const {
    h.u64(alive_);
    for (std::uint32_t slot = 0; slot < slots_.size(); ++slot) {
        const auto& s = slots_[slot];
        if (!s.alive) continue;
        // Parent and next sibling fix the tree and the child order.
        h.u64(slot).u64(s.generation).u64(s.parent).u64(s.next);
    }
}

Result<EntityHandle> World::create() {
    if (auto error = structural("create")) return *error;
    if (alive_ >= limits_.maxEntities)
        return Error{ErrorCode::Exhausted, "entity", "entity limit " + std::to_string(limits_.maxEntities) + " reached"};
    std::uint32_t slot;
    if (!free_.empty()) {
        slot = free_.back();
        free_.pop_back();
    } else {
        if (slots_.size() >= none) return Error{ErrorCode::Exhausted, "entity", "slot table exhausted"};
        slot = static_cast<std::uint32_t>(slots_.size());
        slots_.push_back({});
    }
    auto& s = slots_[slot];
    s.generation = s.generation ? s.generation : 1;
    s.alive = true;
    s.dirty = true;
    s.parent = s.firstChild = s.lastChild = s.next = s.previous = none;
    s.world = {};
    ++alive_;
    ++structureVersion_;
    return handleOf(slot);
}

EntityHandle World::upcoming(std::size_t index) const noexcept {
    if (index >= free_.size()) return {id_, static_cast<std::uint32_t>(slots_.size() + (index - free_.size())), 1};
    return handleOf(free_[free_.size() - 1 - index]);
}

Status World::destroy(EntityHandle handle) {
    if (auto error = check(handle)) return error;
    if (auto error = structural("destroy")) return error;
    unlink(handle.slot);
    scratch_.assign(1, handle.slot);
    for (std::size_t i = 0; i < scratch_.size(); ++i)
        for (auto c = slots_[scratch_[i]].firstChild; c != none; c = slots_[c].next) scratch_.push_back(c);
    // Free in reverse so the first destroyed slot is the first reused.
    for (auto it = scratch_.rbegin(); it != scratch_.rend(); ++it) {
        const auto slot = *it;
        for (auto& pool : pools_)
            if (pool && pool->contains(slot)) pool->erase(slot);
        auto& s = slots_[slot];
        s.alive = false;
        s.parent = s.firstChild = s.lastChild = s.next = s.previous = none;
        --alive_;
        if (auto next = handleOf(slot).recycled()) {
            s.generation = next->generation;
            free_.push_back(slot);
        }  // Otherwise the slot retires so no stale handle can match it.
    }
    ++structureVersion_;
    return {};
}

void World::unlink(std::uint32_t slot) {
    auto& s = slots_[slot];
    if (s.parent == none) return;
    auto& p = slots_[s.parent];
    touch(s.parent);
    (s.previous == none ? p.firstChild : slots_[s.previous].next) = s.next;
    (s.next == none ? p.lastChild : slots_[s.next].previous) = s.previous;
    s.parent = s.next = s.previous = none;
}

void World::link(std::uint32_t slot, std::uint32_t parent) {
    auto& s = slots_[slot];
    auto& p = slots_[parent];
    s.parent = parent;
    s.previous = p.lastChild;
    s.next = none;
    (p.lastChild == none ? p.firstChild : slots_[p.lastChild].next) = slot;
    p.lastChild = slot;
    touch(parent);
}

void World::touch(std::uint32_t slot) noexcept {
    ++moves_;
    for (; slot != none; slot = slots_[slot].parent) slots_[slot].changed = moves_;
}

bool World::movedSince(EntityHandle handle, std::uint64_t since) const noexcept {
    for (auto s = handle.slot; s != none; s = slots_[s].parent)
        if (slots_[s].moved > since) return true;
    return false;
}

void World::markDirty(std::uint32_t slot) {
    // Invariant: a dirty node has only dirty descendants, so stop at dirty nodes.
    scratch_.assign(1, slot);
    while (!scratch_.empty()) {
        const auto s = scratch_.back();
        scratch_.pop_back();
        if (slots_[s].dirty) continue;
        slots_[s].dirty = true;
        for (auto c = slots_[s].firstChild; c != none; c = slots_[c].next) scratch_.push_back(c);
    }
}

Affine World::localMatrix(std::uint32_t slot) const {
    const auto* t = transforms_->find(slot);
    return t ? t->matrix() : Affine{};
}

const Affine& World::resolve(std::uint32_t slot) {
    scratch_.clear();
    for (auto s = slot; s != none && slots_[s].dirty; s = slots_[s].parent) scratch_.push_back(s);
    for (auto it = scratch_.rbegin(); it != scratch_.rend(); ++it) {
        auto& s = slots_[*it];
        const auto local = localMatrix(*it);
        s.world = s.parent == none ? local : slots_[s.parent].world * local;
        s.dirty = false;
    }
    return slots_[slot].world;
}

Status World::writeTransform(EntityHandle handle, const Transform& local) {
    if (!validTransform(local))
        return Error{ErrorCode::InvalidValue, "core.Transform",
                     "transform needs finite values and a unit quaternion"};
    if (auto* current = transforms_->find(handle.slot)) {
        *current = local;
    } else {
        if (auto error = structural("add")) return error;
        transforms_->insert(handle, local);
        ++structureVersion_;
    }
    slots_[handle.slot].moved = ++moves_;
    markDirty(handle.slot);
    return {};
}

Status World::setTransform(EntityHandle handle, const Transform& local) {
    if (auto error = check(handle)) return error;
    return writeTransform(handle, local);
}

Status World::setParent(EntityHandle child, std::optional<EntityHandle> parent, bool keepWorld) {
    if (auto error = check(child, "child")) return error;
    if (parent)
        if (auto error = check(*parent, "parent")) return error;
    if (auto error = structural("reparent")) return error;
    const auto target = parent ? parent->slot : none;
    if (slots_[child.slot].parent == target) return {};
    for (auto s = target; s != none; s = slots_[s].parent)
        if (s == child.slot)
            return Error{ErrorCode::Cycle, "parent", describe(*parent) + " is the child or one of its descendants"};
    std::optional<Transform> local;
    if (keepWorld) {
        const auto world = resolve(child.slot);
        Affine relative = world;
        if (parent) {
            const auto inverse = resolve(target).inverse();
            if (!inverse) return Error{ErrorCode::InvalidValue, "parent", "parent world transform is singular"};
            relative = *inverse * world;
        }
        local = Transform::decompose(relative);
        if (!local) return Error{ErrorCode::InvalidValue, "child", "keeping the world pose would need shear"};
        if (!transforms_->contains(child.slot) && *local == Transform{}) local.reset();
    }
    if (local) {
        if (!validTransform(*local))
            return Error{ErrorCode::InvalidValue, "child", "keeping the world pose produced an invalid transform"};
        if (auto* current = transforms_->find(child.slot)) *current = *local;
        else transforms_->insert(child, *local);
    }
    unlink(child.slot);
    if (parent) link(child.slot, target);
    slots_[child.slot].dirty = false;  // Force propagation below.
    slots_[child.slot].moved = ++moves_;
    markDirty(child.slot);
    ++structureVersion_;
    return {};
}

std::optional<EntityHandle> World::parent(EntityHandle handle) const {
    if (!alive(handle) || slots_[handle.slot].parent == none) return {};
    return handleOf(slots_[handle.slot].parent);
}

std::vector<EntityHandle> World::children(EntityHandle handle) const {
    std::vector<EntityHandle> result;
    if (!alive(handle)) return result;
    for (auto c = slots_[handle.slot].firstChild; c != none; c = slots_[c].next) result.push_back(handleOf(c));
    return result;
}

Result<Affine> World::worldTransform(EntityHandle handle) {
    if (auto error = check(handle)) return *error;
    return resolve(handle.slot);
}

Result<std::uint32_t> World::registerRecord(std::string name, std::size_t stride) {
    if (auto error = structural("register")) return *error;
    if (name.empty()) return Error{ErrorCode::InvalidValue, "component", "component name is empty"};
    if (stride == 0 || stride > 4096)
        return Error{ErrorCode::OutOfRange, name, "record stride must be 1 to 4096 values"};
    if (hasComponentName(name)) return Error{ErrorCode::DuplicateComponent, name, "component name already used"};
    const auto type = detail::nextComponentType();
    if (pools_.size() <= type) pools_.resize(std::size_t(type) + 1);
    pools_[type] = std::make_unique<detail::RecordPool>(std::move(name), stride);
    ++structureVersion_;
    return type;
}

Status World::unregisterRecord(std::uint32_t type) {
    if (!recordPool(type)) return Error{ErrorCode::MissingComponent, "component", "not a runtime-defined component"};
    if (auto error = structural("unregister")) return error;
    pools_[type].reset();
    ++structureVersion_;
    return {};
}

Result<std::uint32_t> World::registerPool(std::unique_ptr<detail::PoolBase> pool) {
    if (auto error = structural("register")) return *error;
    if (!pool || pool->name().empty()) return Error{ErrorCode::InvalidValue, "component", "component name is empty"};
    if (hasComponentName(pool->name())) return Error{ErrorCode::DuplicateComponent, pool->name(), "component name already used"};
    const auto type = detail::nextComponentType();
    if (pools_.size() <= type) pools_.resize(std::size_t(type) + 1);
    if (dynamicPools_.size() <= type) dynamicPools_.resize(std::size_t(type) + 1, 0);
    pools_[type] = std::move(pool);
    dynamicPools_[type] = 1;
    ++structureVersion_;
    return type;
}

Status World::unregisterPool(std::uint32_t type) {
    const bool isDynamic = type < dynamicPools_.size() && dynamicPools_[type] != 0;
    if (!isDynamic || type >= pools_.size() || !pools_[type])
        return Error{ErrorCode::MissingComponent, "component", "not a runtime-defined component"};
    if (auto error = structural("unregister")) return error;
    pools_[type].reset();
    dynamicPools_[type] = 0;
    ++structureVersion_;
    return {};
}

Status World::reshapeRecord(std::uint32_t type, std::size_t stride,
                            const std::function<void(const double*, double*)>& convert) {
    auto* p = const_cast<detail::RecordPool*>(recordPool(type));
    if (!p) return Error{ErrorCode::MissingComponent, "component", "not a runtime-defined component"};
    if (auto error = structural("reshape")) return error;
    if (stride == 0 || stride > 4096)
        return Error{ErrorCode::OutOfRange, p->name(), "record stride must be 1 to 4096 values"};
    p->reshape(stride, convert);
    ++structureVersion_;
    return {};
}

Status World::addRecord(std::uint32_t type, EntityHandle handle, std::span<const double> values) {
    auto* p = const_cast<detail::RecordPool*>(recordPool(type));
    if (!p) return Error{ErrorCode::MissingComponent, "component", "not a runtime-defined component"};
    if (auto error = check(handle)) return error;
    if (auto error = structural("add")) return error;
    if (values.size() != p->stride())
        return Error{ErrorCode::InvalidValue, p->name(),
                     "expected " + std::to_string(p->stride()) + " values, got " + std::to_string(values.size())};
    for (auto v : values)
        if (!std::isfinite(v)) return Error{ErrorCode::InvalidValue, p->name(), "record values must be finite"};
    if (p->contains(handle.slot)) return Error{ErrorCode::DuplicateComponent, p->name(), "entity already has this component"};
    p->insert(handle, values);
    ++structureVersion_;
    return {};
}

Status World::removeRecord(std::uint32_t type, EntityHandle handle) {
    auto* p = const_cast<detail::RecordPool*>(recordPool(type));
    if (!p) return Error{ErrorCode::MissingComponent, "component", "not a runtime-defined component"};
    if (auto error = check(handle)) return error;
    if (auto error = structural("remove")) return error;
    if (!p->contains(handle.slot)) return Error{ErrorCode::MissingComponent, p->name(), "entity does not have this component"};
    p->erase(handle.slot);
    ++structureVersion_;
    return {};
}

Status World::join(std::span<const std::uint32_t> types, const std::function<void(EntityHandle)>& fn) {
    std::vector<const detail::PoolBase*> pools;
    for (auto type : types) {
        auto* p = pool(type);
        if (!p) return Error{ErrorCode::MissingComponent, "component", "component type not registered in this world"};
        pools.push_back(p);
    }
    if (pools.empty()) return Error{ErrorCode::InvalidValue, "component", "join needs at least one type"};
    const auto* driver = *std::min_element(pools.begin(), pools.end(), [](auto* a, auto* b) { return a->size() < b->size(); });
    Borrow borrow(*this);
    const auto handles = driver->handles();
    for (std::size_t i = 0; i < handles.size(); ++i) {
        bool all = true;
        for (auto* p : pools) all = all && p->contains(handles[i].slot);
        if (all) fn(handles[i]);
    }
    return {};
}

void World::updateTransforms() {
    for (std::uint32_t slot = 0; slot < slots_.size(); ++slot)
        if (slots_[slot].alive && slots_[slot].dirty) resolve(slot);
}
}
