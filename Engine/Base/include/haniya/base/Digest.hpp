#pragma once
// 64-bit state digests for replay and diagnostics. Values are fed with their type and, for
// strings, their length, so {"ab", "c"} and {"a", "bc"} differ. Floats are hashed by value:
// -0 equals 0 and every NaN is the same NaN. Not cryptographic; build keys use their own hash.
#include <haniya/base/Id.hpp>
#include <haniya/base/Math.hpp>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace haniya::base {
class Hasher {
public:
    Hasher& u64(std::uint64_t v) noexcept { return mix(1, v); }
    Hasher& i64(std::int64_t v) noexcept { return mix(2, static_cast<std::uint64_t>(v)); }
    Hasher& f64(double v) noexcept {
        if (v == 0) v = 0;
        if (std::isnan(v)) return mix(3, 0x7ff8000000000000ull);
        return mix(3, std::bit_cast<std::uint64_t>(v));
    }
    Hasher& f32(float v) noexcept { return f64(double(v)); }
    Hasher& boolean(bool v) noexcept { return mix(4, v ? 1 : 0); }
    Hasher& text(std::string_view s) noexcept {
        mix(5, s.size());
        std::size_t i = 0;
        for (; i + 8 <= s.size(); i += 8) {
            std::uint64_t w;
            std::memcpy(&w, s.data() + i, 8);
            word(w);
        }
        std::uint64_t tail = 0;
        std::memcpy(&tail, s.data() + i, s.size() - i);
        return word(tail);
    }
    std::uint64_t value() const noexcept {
        std::uint64_t h = state_;
        h ^= h >> 33;
        h *= 0xff51afd7ed558ccdull;
        h ^= h >> 33;
        h *= 0xc4ceb9fe1a85ec53ull;
        h ^= h >> 33;
        return h;
    }

private:
    Hasher& mix(std::uint64_t tag, std::uint64_t v) noexcept {
        word(tag);
        return word(v);
    }
    Hasher& word(std::uint64_t w) noexcept {
        state_ = (state_ ^ (w + 0x9e3779b97f4a7c15ull + (state_ << 6) + (state_ >> 2))) * 0x100000001b3ull;
        return *this;
    }
    std::uint64_t state_ = 0xcbf29ce484222325ull;
};

// Value hashes for shared types. Entity handles hash slot and generation, never the world id,
// so equal states in different worlds hash equally.
inline void hashValue(Hasher& h, Vec3 v) noexcept { h.f32(v.x).f32(v.y).f32(v.z); }
inline void hashValue(Hasher& h, Quat q) noexcept { h.f32(q.x).f32(q.y).f32(q.z).f32(q.w); }
inline void hashValue(Hasher& h, EntityHandle e) noexcept {
    h.u64(e.valid() ? (std::uint64_t(e.generation) << 32 | e.slot) : 0);
}
inline void hashValue(Hasher& h, Tick t) noexcept { h.u64(t.value); }

inline std::string hex(std::uint64_t v) {
    constexpr char digits[] = "0123456789abcdef";
    std::string s(16, '0');
    for (int i = 15; i >= 0; --i, v >>= 4) s[std::size_t(i)] = digits[v & 15];
    return s;
}
}
