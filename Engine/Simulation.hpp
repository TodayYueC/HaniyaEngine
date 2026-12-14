#pragma once

#include "Engine/Scene.hpp"
#include <cstddef>
#include <span>

namespace haniya {
inline constexpr double tickSeconds = 1.0 / 60;
struct Input {
    float right = 0;
    float forward = 0;
};

// A simulation owns its snapshot. Play mode must never mutate authoring data.
class Simulation {
public:
    explicit Simulation(Scene initial);
    const Scene& world() const noexcept { return world_; }
    std::uint64_t ticks() const noexcept { return ticks_; }
    void step(Input input = {});
    void advance(double elapsed, Input input = {});

private:
    Scene world_;
    std::vector<std::size_t> moving_;
    std::size_t player_;
    std::uint64_t ticks_ = 0;
    double remainder_ = 0;
};
}
