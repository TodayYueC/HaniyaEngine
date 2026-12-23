#pragma once
// Texels as plain numbers, one after the other.
#include <haniya/render/Resources.hpp>
#include <cstdint>
#include <span>
#include <vector>

namespace haniya::render {
enum class NumberKind : std::uint8_t { U8, U16, U32, I8, I16, I32, F32 };
struct Pixels {
    std::uint32_t width{}, height{}, channels{};
    NumberKind kind{};
    std::vector<std::uint8_t> data;  // Rows from the top.
};
// 8 and 16-bit channels stay the whole numbers they are; halves, packed formats and depth become floats.
Pixels numbersOf(PixelFormat format, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> texels);
}
