#include <haniya/base/Sha256.hpp>
#include "Sha256.x86.hpp"
#include <algorithm>
#include <bit>
#include <cstring>

namespace haniya::base {
namespace {
constexpr std::uint32_t constants[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
}

void Sha256::blocks(const std::uint8_t* data, std::size_t count) noexcept {
#if defined(HANIYA_SHA_TARGET)
    static const bool fast = shaInstructions();
    if (fast) return shaBlocks(state_.data(), constants, data, count);
#endif
    for (; count; --count, data += 64) block(data);
}

void Sha256::block(const std::uint8_t* data) noexcept {
    std::uint32_t w[64];
    for (int i = 0; i < 16; ++i, data += 4)
        w[i] = std::uint32_t(data[0]) << 24 | std::uint32_t(data[1]) << 16 | std::uint32_t(data[2]) << 8 | data[3];
    for (int i = 16; i < 64; ++i) {
        const auto a = w[i - 15], b = w[i - 2];
        w[i] = w[i - 16] + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ a >> 3) + w[i - 7] + (std::rotr(b, 17) ^ std::rotr(b, 19) ^ b >> 10);
    }
    auto [a, b, c, d, e, f, g, h] = state_;
    for (int i = 0; i < 64; ++i) {
        const auto t = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + ((e & f) ^ (~e & g)) + constants[i] + w[i];
        const auto u = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t;
        d = c; c = b; b = a; a = t + u;
    }
    const std::uint32_t add[8] = {a, b, c, d, e, f, g, h};
    for (int i = 0; i < 8; ++i) state_[std::size_t(i)] += add[i];
}

Sha256& Sha256::bytes(std::span<const std::uint8_t> data) noexcept {
    if (data.empty()) return *this;
    const auto have = std::size_t(size_ % 64);
    size_ += data.size();
    if (have) {
        const auto take = std::min(data.size(), 64 - have);
        std::memcpy(pending_.data() + have, data.data(), take);
        if (have + take < 64) return *this;
        blocks(pending_.data(), 1);
        data = data.subspan(take);
    }
    if (const auto whole = data.size() / 64) {
        blocks(data.data(), whole);
        data = data.subspan(whole * 64);
    }
    if (!data.empty()) std::memcpy(pending_.data(), data.data(), data.size());
    return *this;
}

Sha256& Sha256::u64(std::uint64_t value) noexcept {
    std::uint8_t out[8];
    for (int i = 0; i < 8; ++i) out[i] = std::uint8_t(value >> (56 - 8 * i));
    return bytes(out);
}

std::array<std::uint8_t, 32> Sha256::digest() noexcept {
    const auto bits = size_ * 8;
    constexpr std::uint8_t end[64] = {0x80};
    const auto have = std::size_t(size_ % 64);
    bytes({end, have < 56 ? 56 - have : 120 - have});
    u64(bits);
    std::array<std::uint8_t, 32> out;
    for (std::size_t i = 0; i < 32; ++i) out[i] = std::uint8_t(state_[i / 4] >> (24 - 8 * (i % 4)));
    return out;
}

std::string Sha256::hex() noexcept {
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    for (const auto byte : digest()) out += digits[byte >> 4], out += digits[byte & 15];
    return out;
}
}
