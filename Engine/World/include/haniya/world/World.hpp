#pragma once
#include <haniya/base/Digest.hpp>
#include <haniya/base/Id.hpp>
#include <haniya/base/Math.hpp>
#include <haniya/base/Result.hpp>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace haniya::world {
using base::Affine;
using base::EntityHandle;
using base::Error;
using base::ErrorCode;
using base::Quat;
using base::Vec3;
template<class T> using Result = base::Result<T>;
// Empty means success. Every failing call leaves the world unchanged.
using Status = std::optional<Error>;

// Local pose relative to the parent. Written only through World::setTransform so the cache stays valid.
struct Transform {
    Vec3 position{};
    Quat rotation{};
    Vec3 scale{1,1,1};
    bool operator==(const Transform&) const = default;
    Affine matrix() const noexcept;
    // Finite components and a unit quaternion within 1e-4.
    bool valid() const noexcept;
    // Splits a basis without shear. Negative determinants flip the X scale.
    static std::optional<Transform> decompose(const Affine& matrix) noexcept;
};

inline void hashValue(base::Hasher& h, const Transform& t) noexcept {
    hashValue(h, t.position);
    hashValue(h, t.rotation);
    hashValue(h, t.scale);
}

// Components with a hashValue(Hasher&, const T&) overload, found by argument-dependent lookup,
// take part in state digests. Declare it next to the component so every user sees it.
template<class T> concept Hashable = requires(base::Hasher& h, const T& v) { hashValue(h, v); };

struct Limits {
    std::uint32_t maxEntities = 0xfffffffeu;  // Slots are 32-bit; tests lower it.
};

namespace detail {
std::uint32_t nextComponentType() noexcept;
template<class T> std::uint32_t componentType() noexcept {
    static const std::uint32_t type = nextComponentType();
    return type;
}

class PoolBase {
public:
    explicit PoolBase(std::string name) : name_(std::move(name)) {}
    virtual ~PoolBase() = default;
    const std::string& name() const noexcept { return name_; }
    bool contains(std::uint32_t slot) const noexcept { return slot < sparse_.size() && sparse_[slot] != 0; }
    std::size_t size() const noexcept { return handles_.size(); }
    std::span<const EntityHandle> handles() const noexcept { return handles_; }
    // Doubles per entity for runtime-defined records. Zero for C++ component pools.
    virtual std::size_t stride() const noexcept { return 0; }
    // Whether values can be digested, and the value of the entity in a slot (which must be present).
    virtual bool hashable() const noexcept = 0;
    virtual void hashSlot(std::uint32_t slot, base::Hasher& h) const = 0;
    // Back-fill with the last entry. Callers never see dense positions.
    void erase(std::uint32_t slot) {
        const std::size_t index = sparse_[slot] - 1, last = handles_.size() - 1;
        if (index != last) {
            handles_[index] = handles_[last];
            sparse_[handles_[index].slot] = static_cast<std::uint32_t>(index + 1);
            moveData(last, index);
        }
        handles_.pop_back();
        popData();
        sparse_[slot] = 0;
    }

protected:
    std::size_t indexOf(std::uint32_t slot) const noexcept { return sparse_[slot] - 1; }
    void link(EntityHandle handle) {
        if (sparse_.size() <= handle.slot) sparse_.resize(std::size_t(handle.slot) + 1);
        handles_.push_back(handle);
        sparse_[handle.slot] = static_cast<std::uint32_t>(handles_.size());
    }
    virtual void moveData(std::size_t from, std::size_t to) = 0;
    virtual void popData() = 0;

private:
    std::string name_;
    std::vector<std::uint32_t> sparse_;
    std::vector<EntityHandle> handles_;
};

template<class T>
class Pool final : public PoolBase {
public:
    using PoolBase::PoolBase;
    T* find(std::uint32_t slot) noexcept { return contains(slot) ? &data_[indexOf(slot)] : nullptr; }
    const T* find(std::uint32_t slot) const noexcept { return contains(slot) ? &data_[indexOf(slot)] : nullptr; }
    void insert(EntityHandle handle, T value) {
        data_.push_back(std::move(value));
        try {
            link(handle);
        } catch (...) {
            data_.pop_back();
            throw;
        }
    }
    std::span<T> data() noexcept { return data_; }
    bool hashable() const noexcept override { return Hashable<T>; }
    void hashSlot(std::uint32_t slot, base::Hasher& h) const override {
        if constexpr (Hashable<T>) hashValue(h, data_[indexOf(slot)]);
        else (void)slot, (void)h;
    }

private:
    void moveData(std::size_t from, std::size_t to) override { data_[to] = std::move(data_[from]); }
    void popData() override { data_.pop_back(); }
    std::vector<T> data_;
};

// Component defined at run time (for example by a game module): a fixed number of doubles per entity.
// Field meaning, defaults and ranges belong to the defining layer.
class RecordPool final : public PoolBase {
public:
    RecordPool(std::string name, std::size_t stride) : PoolBase(std::move(name)), stride_(stride) {}
    std::size_t stride() const noexcept override { return stride_; }
    bool hashable() const noexcept override { return true; }
    void hashSlot(std::uint32_t slot, base::Hasher& h) const override {
        const double* row = &data_[indexOf(slot) * stride_];
        for (std::size_t i = 0; i < stride_; ++i) h.f64(row[i]);
    }
    double* find(std::uint32_t slot) noexcept { return contains(slot) ? &data_[indexOf(slot) * stride_] : nullptr; }
    const double* find(std::uint32_t slot) const noexcept {
        return contains(slot) ? &data_[indexOf(slot) * stride_] : nullptr;
    }
    void insert(EntityHandle handle, std::span<const double> values) {
        data_.insert(data_.end(), values.begin(), values.end());
        try {
            link(handle);
        } catch (...) {
            data_.resize(data_.size() - stride_);
            throw;
        }
    }
    // Rebuilds every row with a new stride. convert(old, fresh) fills one row.
    template<class Convert> void reshape(std::size_t stride, Convert&& convert) {
        std::vector<double> fresh(size() * stride);
        for (std::size_t i = 0; i < size(); ++i) convert(&data_[i * stride_], &fresh[i * stride]);
        data_.swap(fresh);
        stride_ = stride;
    }

private:
    void moveData(std::size_t from, std::size_t to) override {
        std::copy_n(&data_[from * stride_], stride_, &data_[to * stride_]);
    }
    void popData() override { data_.resize(data_.size() - stride_); }
    std::size_t stride_;
    std::vector<double> data_;
};
}

class World {
public:
    explicit World(Limits limits = {});
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    ~World();

    std::uint64_t id() const noexcept { return id_; }
    std::size_t size() const noexcept { return alive_; }
    // Increments on every create, destroy, add, remove and reparent.
    std::uint64_t structureVersion() const noexcept { return structureVersion_; }
    const Limits& limits() const noexcept { return limits_; }
    // True while a query or Freeze is active. Structural calls then return world.locked.
    bool locked() const noexcept { return borrows_ != 0; }
    class Freeze {
    public:
        explicit Freeze(World& world) : world_(&world) { ++world_->borrows_; }
        Freeze(Freeze&& other) noexcept : world_(std::exchange(other.world_, nullptr)) {}
        Freeze(const Freeze&) = delete;
        Freeze& operator=(const Freeze&) = delete;
        Freeze& operator=(Freeze&&) = delete;
        ~Freeze() { if (world_) --world_->borrows_; }
    private:
        World* world_;
    };
    // Type-erased pool access for command validation. Null when the type is not registered.
    const detail::PoolBase* pool(std::uint32_t type) const noexcept {
        return type < pools_.size() ? pools_[type].get() : nullptr;
    }
    // Upper bound of type indices; pool(type) is null for unused ones.
    std::uint32_t typeCount() const noexcept { return static_cast<std::uint32_t>(pools_.size()); }
    // Live entities in slot order with their parent and sibling links, for state digests.
    void hashEntities(base::Hasher& h) const;
    // Live entity in a slot, if any.
    std::optional<EntityHandle> live(std::uint32_t slot) const noexcept {
        if (slot >= slots_.size() || !slots_[slot].alive) return {};
        return handleOf(slot);
    }
    std::uint32_t slotCount() const noexcept { return static_cast<std::uint32_t>(slots_.size()); }
    template<class T> const std::string* componentName() const noexcept {
        auto* pool = poolOf<T>();
        return pool ? &pool->name() : nullptr;
    }
    bool hasComponentName(std::string_view name) const noexcept { return typeNamed(name).has_value(); }
    std::optional<std::uint32_t> typeNamed(std::string_view name) const noexcept {
        for (std::size_t i = 0; i < pools_.size(); ++i)
            if (pools_[i] && pools_[i]->name() == name) return static_cast<std::uint32_t>(i);
        return {};
    }

    // Runtime-defined components. Returns the new type index; stride is 1 to 4096 doubles.
    [[nodiscard]] Result<std::uint32_t> registerRecord(std::string name, std::size_t stride);
    // Drops a runtime-defined component from every entity. C++ component types cannot be removed.
    [[nodiscard]] Status unregisterRecord(std::uint32_t type);
    // Generic runtime-defined component pools (e.g. typed SoA pools from Engine/Script).
    [[nodiscard]] Result<std::uint32_t> registerPool(std::unique_ptr<detail::PoolBase> pool);
    [[nodiscard]] Status unregisterPool(std::uint32_t type);
    detail::PoolBase* mutablePool(std::uint32_t type) noexcept {
        return type < pools_.size() ? pools_[type].get() : nullptr;
    }
    void bumpStructureVersion() noexcept { ++structureVersion_; }
    Status checkStructural(std::string_view operation) const { return structural(operation); }
    [[nodiscard]] Status reshapeRecord(std::uint32_t type, std::size_t stride,
                                       const std::function<void(const double*, double*)>& convert);
    const detail::RecordPool* recordPool(std::uint32_t type) const noexcept {
        auto* p = pool(type);
        return p && p->stride() ? static_cast<const detail::RecordPool*>(p) : nullptr;
    }
    double* record(std::uint32_t type, EntityHandle handle) noexcept {
        auto* p = const_cast<detail::RecordPool*>(recordPool(type));
        return p && alive(handle) ? p->find(handle.slot) : nullptr;
    }
    const double* record(std::uint32_t type, EntityHandle handle) const noexcept {
        auto* p = recordPool(type);
        return p && alive(handle) ? p->find(handle.slot) : nullptr;
    }
    [[nodiscard]] Status addRecord(std::uint32_t type, EntityHandle handle, std::span<const double> values);
    [[nodiscard]] Status removeRecord(std::uint32_t type, EntityHandle handle);
    // Entities holding every listed type, driven by the smallest pool. fn must not change structure.
    [[nodiscard]] Status join(std::span<const std::uint32_t> types, const std::function<void(EntityHandle)>& fn);

    bool alive(EntityHandle h) const noexcept {
        return h.valid() && h.world == id_ && h.slot < slots_.size() &&
               slots_[h.slot].alive && slots_[h.slot].generation == h.generation;
    }
    // Diagnoses null, foreign and stale handles without touching state.
    Status check(EntityHandle handle, std::string_view path = "entity") const;

    [[nodiscard]] Result<EntityHandle> create();
    // Destroys the entity and every descendant. Their handles never match again.
    [[nodiscard]] Status destroy(EntityHandle handle);

    template<class T> [[nodiscard]] Status registerComponent(std::string name);
    template<class T> std::size_t count() const noexcept {
        auto* pool = poolOf<T>();
        return pool ? pool->size() : 0;
    }
    template<class T> [[nodiscard]] Status add(EntityHandle handle, T value);
    template<class T> [[nodiscard]] Status remove(EntityHandle handle);
    template<class T> bool has(EntityHandle handle) const noexcept { return find<T>(handle) != nullptr; }
    template<class T> T* find(EntityHandle handle) noexcept {
        static_assert(!std::is_same_v<T,Transform>, "write transforms through setTransform");
        auto* pool = poolOf<T>();
        return pool && alive(handle) ? pool->find(handle.slot) : nullptr;
    }
    template<class T> const T* find(EntityHandle handle) const noexcept {
        auto* pool = poolOf<T>();
        return pool && alive(handle) ? pool->find(handle.slot) : nullptr;
    }

    // Visits entities holding every component, starting from the smallest pool. Values may change;
    // structural calls inside fn return world.locked. References are valid only inside fn.
    template<class... Ts, class Fn> [[nodiscard]] Status each(Fn&& fn);
    // One call with contiguous handles and values of a single component.
    template<class T, class Fn> [[nodiscard]] Status batch(Fn&& fn);

    // Adds or replaces the local transform and invalidates the cached subtree.
    [[nodiscard]] Status setTransform(EntityHandle handle, const Transform& local);
    // keepWorld preserves the world pose and fails with value.invalid when that needs shear.
    [[nodiscard]] Status setParent(EntityHandle child, std::optional<EntityHandle> parent, bool keepWorld = true);
    std::optional<EntityHandle> parent(EntityHandle handle) const;
    std::vector<EntityHandle> children(EntityHandle handle) const;
    // Entities without Transform contribute identity. Recomputes only dirty ancestors.
    [[nodiscard]] Result<Affine> worldTransform(EntityHandle handle);
    // Counts every write of a transform and every new parent, so that readers can skip what stayed where it was.
    std::uint64_t moves() const noexcept { return moves_; }
    // Whether the entity or something that it hangs on was moved after moves() was `since`.
    bool movedSince(EntityHandle handle, std::uint64_t since) const noexcept;
    // Whether components of the entity, or anything that hangs on it, came or went after moves() was `since`.
    bool changedSince(EntityHandle handle, std::uint64_t since) const noexcept { return slots_[handle.slot].changed > since; }
    void updateTransforms();
    // Borrow after updateTransforms. Never exposes a stale transform; invalidated by writes.
    // The handle that create() returns after `index` further calls, as long as nothing is destroyed first.
    EntityHandle upcoming(std::size_t index) const noexcept;
    const Affine* cachedTransform(EntityHandle h) const noexcept {
        return alive(h) && !slots_[h.slot].dirty ? &slots_[h.slot].world : nullptr;
    }

private:
    static constexpr std::uint32_t none = UINT32_MAX;
    struct Slot {
        std::uint32_t generation{};
        bool alive{};
        bool dirty{true};
        std::uint32_t parent{none}, firstChild{none}, lastChild{none}, next{none}, previous{none};
        std::uint64_t moved{}, changed{};  // By the count of moves_.
        Affine world{};
    };
    using Borrow = Freeze;

    template<class T> detail::Pool<T>* poolOf() const noexcept {
        const auto type = detail::componentType<T>();
        return type < pools_.size() ? static_cast<detail::Pool<T>*>(pools_[type].get()) : nullptr;
    }
    template<class T> Status requirePool(detail::Pool<T>*& pool) const;
    Status structural(std::string_view operation) const;
    EntityHandle handleOf(std::uint32_t slot) const noexcept { return {id_, slot, slots_[slot].generation}; }
    void markDirty(std::uint32_t slot);
    const Affine& resolve(std::uint32_t slot);
    Affine localMatrix(std::uint32_t slot) const;
    void unlink(std::uint32_t slot);
    void link(std::uint32_t slot, std::uint32_t parent);
    void touch(std::uint32_t slot) noexcept;  // Something about it, or below it, came or went.
    Status writeTransform(EntityHandle handle, const Transform& local);

    std::uint64_t id_;
    Limits limits_;
    std::vector<Slot> slots_;
    std::vector<std::uint32_t> free_;
    std::vector<std::unique_ptr<detail::PoolBase>> pools_;
    std::vector<std::uint8_t> dynamicPools_;
    std::vector<std::uint32_t> scratch_;
    std::size_t alive_{};
    std::uint64_t structureVersion_{}, moves_{};
    std::uint32_t borrows_{};
    detail::Pool<Transform>* transforms_{};
};

template<class T>
Status World::registerComponent(std::string name) {
    static_assert(std::is_move_constructible_v<T> && std::is_move_assignable_v<T>);
    if (auto error = structural("register")) return error;
    if (name.empty()) return Error{ErrorCode::InvalidValue, "component", "component name is empty"};
    const auto type = detail::componentType<T>();
    if (type < pools_.size() && pools_[type])
        return Error{ErrorCode::DuplicateComponent, name, "component type already registered as " + pools_[type]->name()};
    for (const auto& pool : pools_)
        if (pool && pool->name() == name)
            return Error{ErrorCode::DuplicateComponent, name, "component name already used"};
    if (pools_.size() <= type) pools_.resize(std::size_t(type) + 1);
    pools_[type] = std::make_unique<detail::Pool<T>>(std::move(name));
    return {};
}

template<class T>
Status World::requirePool(detail::Pool<T>*& pool) const {
    pool = poolOf<T>();
    if (!pool) return Error{ErrorCode::MissingComponent, "component", "component type not registered in this world"};
    return {};
}

template<class T>
Status World::add(EntityHandle handle, T value) {
    if constexpr (std::is_same_v<T,Transform>) {
        if (has<Transform>(handle))
            return Error{ErrorCode::DuplicateComponent, transforms_->name(), "entity already has this component"};
        return setTransform(handle, value);
    } else {
        detail::Pool<T>* pool{};
        if (auto error = requirePool(pool)) return error;
        if (auto error = check(handle)) return error;
        if (auto error = structural("add")) return error;
        if (pool->contains(handle.slot))
            return Error{ErrorCode::DuplicateComponent, pool->name(), "entity already has this component"};
        pool->insert(handle, std::move(value));
        ++structureVersion_;
        touch(handle.slot);
        return {};
    }
}

template<class T>
Status World::remove(EntityHandle handle) {
    detail::Pool<T>* pool{};
    if (auto error = requirePool(pool)) return error;
    if (auto error = check(handle)) return error;
    if (auto error = structural("remove")) return error;
    if (!pool->contains(handle.slot))
        return Error{ErrorCode::MissingComponent, pool->name(), "entity does not have this component"};
    pool->erase(handle.slot);
    if constexpr (std::is_same_v<T,Transform>) markDirty(handle.slot);
    ++structureVersion_;
    touch(handle.slot);
    return {};
}

template<class... Ts, class Fn>
Status World::each(Fn&& fn) {
    static_assert(sizeof...(Ts) > 0);
    static_assert(((!std::is_same_v<std::remove_const_t<Ts>,Transform> || std::is_const_v<Ts>) && ...),
                  "query Transform as const and write through setTransform");
    std::tuple<detail::Pool<std::remove_const_t<Ts>>*...> pools{};
    Status missing;
    std::apply([&](auto*&... pool) { ((missing ? void() : void(missing = requirePool(pool))), ...); }, pools);
    if (missing) return missing;
    const detail::PoolBase* driver = std::get<0>(pools);
    std::apply([&](auto*... pool) { ((pool->size() < driver->size() ? void(driver = pool) : void()), ...); }, pools);
    Borrow borrow(*this);
    const auto handles = driver->handles();
    for (std::size_t i = 0; i < handles.size(); ++i) {
        const auto handle = handles[i];
        auto found = std::apply([&](auto*... pool) { return std::tuple{pool->find(handle.slot)...}; }, pools);
        if (!std::apply([](auto*... value) { return ((value != nullptr) && ...); }, found)) continue;
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            fn(handle, static_cast<Ts&>(*std::get<I>(found))...);
        }(std::index_sequence_for<Ts...>{});
    }
    return {};
}

template<class T, class Fn>
Status World::batch(Fn&& fn) {
    static_assert(!std::is_same_v<std::remove_const_t<T>,Transform> || std::is_const_v<T>,
                  "query Transform as const and write through setTransform");
    detail::Pool<std::remove_const_t<T>>* pool{};
    if (auto error = requirePool(pool)) return error;
    Borrow borrow(*this);
    fn(pool->handles(), std::span<T>(pool->data()));
    return {};
}
}
