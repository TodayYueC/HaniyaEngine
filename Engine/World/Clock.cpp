#include <haniya/world/Clock.hpp>
#include <string>

namespace haniya::world {
namespace {
constexpr std::int64_t second = 1'000'000'000;
}

base::Result<FixedClock> FixedClock::make(std::uint32_t hz, std::uint32_t maxSteps) {
    if (hz == 0 || hz > 10'000)
        return base::Error{base::ErrorCode::OutOfRange, "clock.hz", "step rate must be between 1 and 10000"};
    if (maxSteps == 0 || maxSteps > 1'000)
        return base::Error{base::ErrorCode::OutOfRange, "clock.maxSteps", "catch-up limit must be between 1 and 1000"};
    return FixedClock(hz, maxSteps);
}

base::Result<FixedClock::Advance> FixedClock::advance(std::chrono::nanoseconds elapsed) {
    // One hour per call keeps elapsed * hz far from overflow.
    if (elapsed.count() < 0 || elapsed.count() > 3600 * second)
        return base::Error{base::ErrorCode::OutOfRange, "clock.elapsed",
                           "elapsed time " + std::to_string(elapsed.count()) + " ns is outside 0 to 1 hour"};
    remainder_ += elapsed.count() * hz_;
    Advance result;
    auto steps = remainder_ / second;
    remainder_ %= second;
    if (steps > maxSteps_) {
        const auto skipped = steps - maxSteps_;
        result.dropped = std::chrono::nanoseconds(skipped * second / hz_);
        dropped_ += result.dropped;
        steps = maxSteps_;
    }
    result.steps = static_cast<std::uint32_t>(steps);
    result.alpha = float(double(remainder_) / double(second));
    return result;
}
}
