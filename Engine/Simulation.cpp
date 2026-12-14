#include "Simulation.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace haniya {
Simulation::Simulation(Scene initial)
    : world_(std::move(initial)), player_(world_.entities.size()) {
    for (std::size_t i = 0; i < world_.entities.size(); ++i) {
        const auto& entity = world_.entities[i];
        if (entity.velocity != Vec3{}) moving_.push_back(i);
        if (entity.id == "player") player_ = i;
    }
}

void Simulation::step(Input input) {
    if (!std::isfinite(input.right) || !std::isfinite(input.forward))
        throw std::invalid_argument("input axes must be finite");
    constexpr float dt = static_cast<float>(tickSeconds);
    for (auto index : moving_) {
        auto& e = world_.entities[index];
        for (int axis = 0; axis < 3; ++axis)
            e.position[axis] += dt * e.velocity[axis];
    }
    if (player_ < world_.entities.size()) {
        auto& e = world_.entities[player_];
        const bool flat = e.kind == "rect" || e.kind == "disc";
        const float length = std::max(1.f, std::hypot(input.right, input.forward));
        const float distance = (flat ? 240.f : 4.f) * dt / length;
        e.position[0] += input.right * distance;
        e.position[flat ? 1 : 2] -= input.forward * distance;
    }
    ++ticks_;
}

void Simulation::advance(double elapsed, Input input) {
    if (!std::isfinite(elapsed) || elapsed < 0)
        throw std::invalid_argument("elapsed seconds must be finite and non-negative");
    // Bound catch-up after a breakpoint or window drag. Replays call step directly.
    remainder_ += std::min(elapsed, 8 * tickSeconds);
    while (remainder_ >= tickSeconds) {
        step(input);
        remainder_ -= tickSeconds;
    }
}
}
