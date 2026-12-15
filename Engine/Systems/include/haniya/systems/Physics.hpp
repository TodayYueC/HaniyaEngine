#pragma once
#include <haniya/systems/Common.hpp>
#include <memory>

namespace haniya::systems {

// Box collider in local units. round uses half.x as an axis-aligned radius, like legacy discs and
// spheres. flat colliders resolve in the XY plane only.
struct Collider {
    enum class Kind : std::uint8_t { Static, Kinematic };
    Kind kind = Kind::Static;
    Vec3 half{.5f, .5f, .5f};
    bool flat = false;
    bool round = false;
};

// Desired velocity in the parent's space. displacement is a one-tick offset, such as player
// control, applied with the velocity and then cleared. The physics system is the only consumer.
struct Motion {
    Vec3 velocity{};
    Vec3 displacement{};
};

inline void hashValue(base::Hasher& h, const Collider& c) noexcept {
    h.u64(std::uint64_t(c.kind));
    hashValue(h, c.half);
    h.boolean(c.flat).boolean(c.round);
}
inline void hashValue(base::Hasher& h, const Motion& m) noexcept {
    hashValue(h, m.velocity);
    hashValue(h, m.displacement);
}

struct Contact {
    EntityHandle mover;
    EntityHandle obstacle;
    Vec3 normal;
    Vec3 position;  // Mover center at impact, in world space.
};

// Static proxies follow world transforms and rebuild their tree when the set or a pose changes.
// Kinematic colliders must be roots and sweep against statics with sliding.
class Physics {
public:
    struct Stats {
        std::size_t statics{};
        std::size_t rebuilds{};
    };

    // Registers core.Collider, core.Motion and the stream core.Contact, then adds the
    // core.physics system in the physics phase. The returned object must outlive the simulation.
    static Result<std::unique_ptr<Physics>> install(Simulation& simulation);
    ~Physics();
    Stats stats() const noexcept { return stats_; }
    // Statics overlapping the collider's current pose, in slot order.
    std::vector<EntityHandle> overlaps(World& world, EntityHandle handle);

private:
    Physics();
    Status step(StepContext& context);
    struct Impl;
    std::unique_ptr<Impl> impl_;
    Stats stats_;
};
}
