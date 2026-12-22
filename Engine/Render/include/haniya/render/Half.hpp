#pragma once
// IEEE 754 half floats, the numbers of RGBA16F and R16F pixels.
#include <bit>
#include <cmath>
#include <cstdint>

namespace haniya::render {
// Rounds to nearest even; magnitudes past 65504 become infinite.
inline std::uint16_t toHalf(float value) noexcept {
    const auto bits = std::bit_cast<std::uint32_t>(value);
    const auto sign = std::uint16_t((bits >> 16) & 0x8000u);
    const auto magnitude = bits & 0x7fffffffu;
    if (magnitude > 0x7f800000u) return std::uint16_t(sign | 0x7e00u);
    if (magnitude >= 0x477ff000u) return std::uint16_t(sign | 0x7c00u);
    if (magnitude >= 0x38800000u) return std::uint16_t(sign | ((magnitude - 0x38000000u + 0xfffu + ((magnitude >> 13) & 1u)) >> 13));
    return std::uint16_t(sign | std::uint32_t(std::nearbyint(std::abs(value) * 16777216.f)));
}

inline float fromHalf(std::uint16_t half) noexcept {
    const std::uint32_t sign = std::uint32_t(half & 0x8000u) << 16, exponent = (half >> 10) & 31u, fraction = half & 1023u;
    if (exponent == 31) return std::bit_cast<float>(sign | 0x7f800000u | (fraction << 13));
    if (exponent) return std::bit_cast<float>(sign | ((exponent + 112u) << 23) | (fraction << 13));
    return std::copysign(float(fraction) * (1.f / 16777216.f), std::bit_cast<float>(sign | 0x3f800000u));
}
}
