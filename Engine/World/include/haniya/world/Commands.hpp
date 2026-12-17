#pragma once
#include <haniya/world/World.hpp>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace haniya::world {
// Temporary token for an entity spawned in the current commit group (one tick).
struct Pending {
    std::uint64_t group{};
    std::uint32_t index{};
    bool operator==(const Pending&) const = default;
};
using Target = std::variant<EntityHandle, Pending>;

namespace detail {
struct Payload {
    virtual ~Payload() = default;
    virtual Status apply(World& world, EntityHandle handle) = 0;
};
template<class T> struct AddPayload final : Payload {
    explicit AddPayload(T v) : value(std::move(v)) {}
    Status apply(World& world, EntityHandle handle) override { return world.add<T>(handle, std::move(value)); }
    T value;
};
template<class T> struct RemovePayload final : Payload {
    Status apply(World& world, EntityHandle handle) override { return world.remove<T>(handle); }
};
struct AddRecordPayload final : Payload {
    AddRecordPayload(std::uint32_t t, std::vector<double> v) : type(t), values(std::move(v)) {}
    Status apply(World& world, EntityHandle handle) override { return world.addRecord(type, handle, values); }
    std::uint32_t type;
    std::vector<double> values;
};
struct RemoveRecordPayload final : Payload {
    explicit RemoveRecordPayload(std::uint32_t t) : type(t) {}
    Status apply(World& world, EntityHandle handle) override { return world.removeRecord(type, handle); }
    std::uint32_t type;
};
}

// Structural changes recorded by one system during one tick. Simulation validates every buffer
// of the tick together and applies all of them or none. Recording never touches the world.
class Commands {
public:
    enum class Kind : std::uint8_t { Spawn, Destroy, Add, Remove, SetTransform, SetParent };
    struct Command {
        Kind kind;
        Target target;
        std::optional<Target> parent;
        std::uint32_t type{};
        std::shared_ptr<detail::Payload> payload;
        Transform transform{};
    };

    Commands(std::uint64_t group, std::uint32_t* spawnCounter) : group_(group), spawned_(spawnCounter) {}
    Pending spawn() {
        const Pending token{group_, (*spawned_)++};
        list_.push_back({Kind::Spawn, token, {}, 0, nullptr, {}});
        return token;
    }
    // Destroys the target and its descendants at commit time.
    void destroy(Target target) { list_.push_back({Kind::Destroy, target, {}, 0, nullptr, {}}); }
    template<class T> void add(Target target, T value) {
        static_assert(!std::is_same_v<T,Transform>, "use setTransform");
        list_.push_back({Kind::Add, target, {}, detail::componentType<T>(),
                         std::make_shared<detail::AddPayload<T>>(std::move(value)), {}});
    }
    template<class T> void remove(Target target) {
        list_.push_back({Kind::Remove, target, {}, detail::componentType<T>(),
                         std::make_shared<detail::RemovePayload<T>>(), {}});
    }
    // Runtime-defined components by type index. Values are checked against the stride at commit.
    void addRecord(Target target, std::uint32_t type, std::vector<double> values) {
        list_.push_back({Kind::Add, target, {}, type, std::make_shared<detail::AddRecordPayload>(type, std::move(values)), {}});
    }
    void removeRecord(Target target, std::uint32_t type) {
        list_.push_back({Kind::Remove, target, {}, type, std::make_shared<detail::RemoveRecordPayload>(type), {}});
    }
    void addPayload(Target target, std::uint32_t type, std::shared_ptr<detail::Payload> payload) {
        list_.push_back({Kind::Add, target, {}, type, std::move(payload), {}});
    }
    void removePayload(Target target, std::uint32_t type, std::shared_ptr<detail::Payload> payload) {
        list_.push_back({Kind::Remove, target, {}, type, std::move(payload), {}});
    }
    void setTransform(Target target, const Transform& local) {
        list_.push_back({Kind::SetTransform, target, {}, detail::componentType<Transform>(), nullptr, local});
    }
    // Keeps the local transform. Reparenting that preserves the world pose runs outside the step.
    void setParent(Target child, std::optional<Target> parent) {
        list_.push_back({Kind::SetParent, child, parent, 0, nullptr, {}});
    }
    std::size_t size() const noexcept { return list_.size(); }
    const std::vector<Command>& list() const noexcept { return list_; }

private:
    std::uint64_t group_;
    std::uint32_t* spawned_;
    std::vector<Command> list_;
};
}
