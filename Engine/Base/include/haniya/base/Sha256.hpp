#pragma once
// SHA-256 (FIPS 180-4), for build keys and for names of files by their content. Digests are written
// as 64 lower-case hexadecimal digits.
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace haniya::base {
class Sha256 {
public:
    Sha256& bytes(std::span<const std::uint8_t> data) noexcept;
    Sha256& raw(std::string_view data) noexcept {
        return bytes({reinterpret_cast<const std::uint8_t*>(data.data()), data.size()});
    }
    // With its length in front, so that ("ab", "c") and ("a", "bc") differ.
    Sha256& text(std::string_view data) noexcept { return u64(data.size()).raw(data); }
    Sha256& u64(std::uint64_t value) noexcept;
    // Ends the message; the object must not be used afterwards.
    std::string hex() noexcept;
    std::array<std::uint8_t, 32> digest() noexcept;  // The same as bytes.

private:
    void blocks(const std::uint8_t* data, std::size_t count) noexcept;
    void block(const std::uint8_t* data) noexcept;
    std::array<std::uint32_t, 8> state_{0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    std::array<std::uint8_t, 64> pending_{};
    std::uint64_t size_ = 0;
};

inline std::string sha256(std::string_view data) { return Sha256{}.raw(data).hex(); }
inline std::string sha256(std::span<const std::uint8_t> data) { return Sha256{}.bytes(data).hex(); }
}
