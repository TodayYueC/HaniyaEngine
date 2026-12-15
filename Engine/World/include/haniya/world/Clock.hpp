#pragma once
#include <haniya/base/Result.hpp>
#include <chrono>
#include <cstdint>

namespace haniya::world {
// Converts real time into fixed steps without drift. Validation, replay and servers call
// Simulation::step directly and never use this clock to decide results.
class FixedClock {
public:
    struct Advance {
        std::uint32_t steps{};
        std::chrono::nanoseconds dropped{};  // Time beyond maxSteps that will never be simulated.
        float alpha{};                       // Fraction of the next step, for presentation only.
    };

    static base::Result<FixedClock> make(std::uint32_t hz = 60, std::uint32_t maxSteps = 8);
    [[nodiscard]] base::Result<Advance> advance(std::chrono::nanoseconds elapsed);
    std::uint32_t hz() const noexcept { return hz_; }
    float stepSeconds() const noexcept { return 1.f / float(hz_); }
    std::chrono::nanoseconds droppedTotal() const noexcept { return dropped_; }

private:
    FixedClock(std::uint32_t hz, std::uint32_t maxSteps) : hz_(hz), maxSteps_(maxSteps) {}
    std::uint32_t hz_;
    std::uint32_t maxSteps_;
    std::int64_t remainder_{};  // Elapsed nanoseconds multiplied by hz, below one second.
    std::chrono::nanoseconds dropped_{};
};
}
