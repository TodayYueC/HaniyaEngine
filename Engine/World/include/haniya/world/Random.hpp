#pragma once
// Deterministic random streams. Each system draws from its own stream, seeded from the
// simulation seed and the stream name, so adding, removing or reordering one system never shifts
// the numbers another system sees. Stream state is part of the state digest.
#include <haniya/base/Digest.hpp>
#include <array>
#include <cstdint>
#include <limits>
#include <string_view>

namespace haniya::world {
// PCG32 (XSH RR) with a 64-bit state and a per-stream increment.
class Random {
public:
    Random() : Random(0, std::string_view{}) {}
    Random(std::uint64_t seed, std::string_view stream) noexcept {
        base::Hasher h;
        h.u64(seed).text(stream);
        const auto key = h.value();
        increment_ = (key << 1) | 1;
        state_ = 0;
        next();
        state_ += seed ^ key;
        next();
        draws_ = 0;
    }
    std::uint32_t next() noexcept {
        const auto old = state_;
        state_ = old * 6364136223846793005ull + increment_;
        const auto shifted = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
        const auto rotation = static_cast<std::uint32_t>(old >> 59u);
        ++draws_;
        return (shifted >> rotation) | (shifted << ((32u - rotation) & 31u));
    }
    // Uniform in [0, 1) with 53 random bits.
    double uniform() noexcept {
        // Separate statements: the order of two calls in one expression is unspecified.
        const std::uint64_t high = next();
        const std::uint64_t low = next();
        const std::uint64_t bits = (high << 21) ^ (low >> 11);
        return double(bits & ((1ull << 53) - 1)) * (1.0 / 9007199254740992.0);
    }
    // Uniform integer in [low, high]; callers ensure low <= high. Rejection keeps it unbiased.
    std::int64_t range(std::int64_t low, std::int64_t high) noexcept {
        const std::uint64_t span = std::uint64_t(high) - std::uint64_t(low) + 1;
        if (span == 0) return std::int64_t(wide());  // The full 64-bit range.
        const std::uint64_t limit = std::numeric_limits<std::uint64_t>::max() - std::numeric_limits<std::uint64_t>::max() % span;
        std::uint64_t x;
        do x = wide(); while (x >= limit);
        return std::int64_t(std::uint64_t(low) + x % span);
    }
    std::uint64_t draws() const noexcept { return draws_; }
    // To go on later from here.
    std::array<std::uint64_t, 3> state() const noexcept { return {state_, increment_, draws_}; }
    explicit Random(const std::array<std::uint64_t, 3>& state) noexcept : state_(state[0]), increment_(state[1] | 1), draws_(state[2]) {}
    bool operator==(const Random&) const = default;

private:
    friend void hashValue(base::Hasher& h, const Random& r) noexcept { h.u64(r.state_).u64(r.increment_).u64(r.draws_); }
    std::uint64_t wide() noexcept {
        const std::uint64_t high = next();
        return (high << 32) | next();
    }
    std::uint64_t state_{}, increment_{}, draws_{};
};
}
