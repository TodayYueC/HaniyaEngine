#include "Simulation.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace haniya {
Simulation::Simulation(Scene initial)
    : world_(worldSpace(std::move(initial), &followers_, &camera_)), collision_(world_),
      objectives_(world_), player_(world_.entities.size()) {
    std::vector<bool> inherited;
    if (!followers_.empty()) {
        inherited.resize(world_.entities.size());
        for (const auto& link : followers_) inherited[link.child] = true;
    }
    for (std::size_t i = 0; i < world_.entities.size(); ++i) {
        const auto& entity = world_.entities[i];
        if (entity.body == Body::Kinematic) {
            const auto overlaps = collision_.overlaps(entity);
            if (!overlaps.empty())
                throw std::invalid_argument(entity.id + " starts inside " + world_.entities[overlaps.front()].id);
            if (entity.velocity != Vec3{} || entity.id == "player" || !world_.script.empty())
                kinematic_.push_back(i);
        } else if (entity.body == Body::Static) {
            if (entity.velocity != Vec3{} || entity.id == "player")
                throw std::invalid_argument("invalid static body: " + entity.id);
        } else if (entity.velocity != Vec3{} && (inherited.empty() || !inherited[i])) moving_.push_back(i);
        if (entity.id == "player") player_ = i;
    }
}

void Simulation::step(Input input) {
    if (!std::isfinite(input.right) || !std::isfinite(input.forward))
        throw std::invalid_argument("input axes must be finite");
    constexpr float dt = static_cast<float>(tickSeconds);
    if (!world_.script.empty()) script_.step(world_,ticks_+1,input,objectives_.collected());
    contacts_.clear();
    const Vec3 start = objectives_.active() ? world_.entities.at(player_).position : Vec3{};
    for (auto index : moving_) {
        auto& e = world_.entities[index];
        for (int axis = 0; axis < 3; ++axis)
            e.position[axis] += dt * e.velocity[axis];
    }
    Vec3 control{};
    if (player_ < world_.entities.size()) {
        auto& e = world_.entities[player_];
        const bool flat = e.flat();
        const float length = std::max(1.f, std::hypot(input.right, input.forward));
        const float distance = (flat ? 240.f : 4.f) * dt / length;
        control[0] = input.right * distance;
        control[flat ? 1 : 2] = -input.forward * distance;
        if (e.body == Body::None)
            for (int a = 0; a < 3; ++a) e.position[a] += control[a];
    }
    for (auto index : kinematic_) {
        auto& e = world_.entities[index];
        Vec3 delta = index == player_ ? control : Vec3{};
        for (int a = 0; a < 3; ++a) delta[a] += dt * e.velocity[a];
        if (delta != Vec3{}) collision_.move(e, index, delta, contacts_);
    }
    // Resolve after collisions so visuals follow the displacement actually achieved.
    for (auto& link : followers_) {
        auto& child = world_.entities[link.child];
        const auto& parent = world_.entities[link.parent];
        for (int a = 0; a < 3; ++a) {
            link.local[a] += dt * child.velocity[a];
            child.position[a] = parent.position[a] + link.local[a];
        }
    }
    if (camera_) camera_->update(world_);
    animator_.step(world_);
    ++ticks_;
    if (objectives_.active()) objectives_.update(world_, player_, start, contacts_, ticks_);
}

unsigned FixedClock::consume(double elapsed) {
    if (!std::isfinite(elapsed) || elapsed < 0)
        throw std::invalid_argument("elapsed seconds must be finite and non-negative");
    // Bound catch-up after a breakpoint or window drag.
    remainder_ += std::min(elapsed, 8 * tickSeconds);
    unsigned ticks = 0;
    while (remainder_ >= tickSeconds) {
        ++ticks;
        remainder_ -= tickSeconds;
    }
    return ticks;
}

void Simulation::advance(double elapsed, Input input) {
    for (auto ticks = clock_.consume(elapsed); ticks; --ticks) step(input);
}
}
