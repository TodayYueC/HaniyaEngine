#pragma once

#include "Collision.hpp"
#include "Hierarchy.hpp"
#include "Objectives.hpp"
#include "SpriteAnimator.hpp"
#include "Script.hpp"
#include <cstddef>
#include <span>

namespace haniya {
inline constexpr double tickSeconds = 1.0 / 60;
struct Input {
    float right = 0;
    float forward = 0;
    bool operator==(const Input&) const = default;
};

class FixedClock {
public:
    unsigned consume(double elapsed);
private:
    double remainder_ = 0;
};

// A simulation owns its snapshot. Play mode must never mutate authoring data.
class Simulation {
public:
    explicit Simulation(Scene initial);
    const Scene& world() const noexcept { return world_; }
    std::uint64_t ticks() const noexcept { return ticks_; }
    std::span<const Contact> contacts() const noexcept { return contacts_; }
    const Objectives& objectives() const noexcept { return objectives_; }
    nlohmann::json metrics() const { return script_.metrics(); }
    void step(Input input = {});
    void advance(double elapsed, Input input = {});

private:
    std::vector<Follow> followers_;
    std::optional<CameraBinding> camera_;
    Scene world_;
    SpriteAnimator animator_{world_};
    CollisionWorld collision_;
    Objectives objectives_;
    Script script_{world_};
    std::vector<Contact> contacts_;
    std::vector<std::size_t> moving_;
    std::vector<std::size_t> kinematic_;
    std::size_t player_;
    std::uint64_t ticks_ = 0;
    FixedClock clock_;
};
}
