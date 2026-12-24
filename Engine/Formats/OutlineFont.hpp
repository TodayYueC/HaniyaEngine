#pragma once
// Writes TrueType fonts, so that every kind of font becomes one the text library reads.
#include "Module.hpp"
#include <map>

namespace haniya::formats {
struct Table {
    std::string tag;
    std::vector<std::uint8_t> bytes;
};
// The file of a font with these tables. `flavour` is its first word: 0x00010000 for TrueType outlines.
std::string fontFile(std::uint32_t flavour, std::vector<Table> tables);

struct OutlineGlyph {
    int advance = 0;
    std::vector<std::vector<std::array<int, 2>>> contours;  // Corners in font units, y up, with the inside on the right.
};
struct OutlineFont {
    std::string family;
    int unitsPerEm = 1024, ascender = 0, descender = 0;
    std::vector<OutlineGlyph> glyphs;                    // The first stands for characters that the font lacks.
    std::map<std::uint32_t, std::uint32_t> characters;   // To glyphs.
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> kerning;  // Of glyphs.
};
std::string write(const OutlineFont&);

// Where a grid of values crosses one half, or the edges of its texels when they are all 0 or 1. Corners in texels from the top left, y down,
// with the inside on the right.
std::vector<std::vector<std::array<float, 2>>> outline(const std::vector<float>& values, std::size_t width, std::size_t height);
}
