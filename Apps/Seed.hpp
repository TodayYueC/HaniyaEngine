#pragma once
// Where the random numbers of a game start: ctx.random, Math.random and generator.sessionSeed.
#include <charconv>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <string_view>

namespace haniya {
// Another one for every game that is started, or players would always meet the same one.
inline std::uint64_t newSeed() {
    std::random_device chance;
    return std::uint64_t(chance()) << 32 | chance();
}
inline std::uint64_t seedOf(std::string_view text) {
    std::uint64_t seed = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), seed);
    if (error != std::errc{} || end != text.data() + text.size()) throw std::invalid_argument("--seed expects a whole number from 0 to 18446744073709551615");
    return seed;
}
}  // namespace haniya
