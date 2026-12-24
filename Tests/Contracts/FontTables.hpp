#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace fonttest {
// Reads the parts of a TrueType font that the engine writes.
struct Font {
    const std::vector<std::uint8_t>& b;
    std::uint32_t number(std::size_t at, int size) const {
        std::uint32_t v = 0;
        for (int i = 0; i < size; ++i) v = v << 8 | b.at(at + std::size_t(i));
        return v;
    }
    int whole(std::size_t at) const { return std::int16_t(number(at, 2)); }
    std::size_t table(std::string_view tag) const {
        for (std::uint32_t i = 0; i < number(4, 2); ++i)
            if (std::memcmp(&b[12 + i * 16], tag.data(), 4) == 0) return number(12 + i * 16 + 8, 4);
        return 0;
    }
    std::string bytes(std::string_view tag) const {
        for (std::uint32_t i = 0; i < number(4, 2); ++i)
            if (std::memcmp(&b[12 + i * 16], tag.data(), 4) == 0) return {b.begin() + std::ptrdiff_t(table(tag)), b.begin() + std::ptrdiff_t(table(tag) + number(12 + i * 16 + 12, 4))};
        return {};
    }
    std::uint32_t glyph(std::uint32_t character) const {
        const auto map = table("cmap") + number(table("cmap") + 8, 4);
        for (std::uint32_t i = 0; i < number(map + 12, 4); ++i) {
            const auto group = map + 16 + i * 12;
            if (character >= number(group, 4) && character <= number(group + 4, 4)) return number(group + 8, 4) + character - number(group, 4);
        }
        return 0;
    }
    int advance(std::uint32_t character) const { return int(number(table("hmtx") + glyph(character) * 4, 2)); }
    std::vector<std::vector<std::array<int, 2>>> contours(std::uint32_t character) const {
        const auto loca = table("loca") + glyph(character) * 4, at = table("glyf") + number(loca, 4);
        if (number(loca, 4) == number(loca + 4, 4)) return {};
        std::vector<std::vector<std::array<int, 2>>> out;
        std::size_t points = 0;
        const auto count = number(at, 2);
        for (std::uint32_t c = 0; c < count; ++c) {
            const auto end = number(at + 10 + c * 2, 2) + 1;
            out.emplace_back(end - points);
            points = end;
        }
        auto from = at + 10 + count * 2 + 2 + points;
        for (std::size_t axis = 0; axis < 2; ++axis) {
            int v = 0;
            for (auto& contour : out) for (auto& p : contour) p[axis] = v += whole(from), from += 2;
        }
        return out;
    }
    // Positive for what is filled, less the holes.
    double area(std::uint32_t character) const {
        double sum = 0;
        for (const auto& c : contours(character))
            for (std::size_t i = 0; i < c.size(); ++i) {
                const auto &p = c[i], &q = c[(i + 1) % c.size()];
                sum += double(q[0] - p[0]) * (q[1] + p[1]) / 2;
            }
        return sum;
    }
};
}
