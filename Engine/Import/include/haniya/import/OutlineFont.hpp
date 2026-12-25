#pragma once
// Writes TrueType fonts, so that every kind of font becomes one the text library reads.
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace haniya::importers {
struct Table {
    std::string tag;
    std::vector<std::uint8_t> bytes;
};
// The file of a font with these tables. `flavour` is its first word: 0x00010000 for TrueType outlines.
std::string fontFile(std::uint32_t flavour, std::vector<Table> tables);

struct FontPoint {
    int x = 0, y = 0;
    bool control = false;  // Of a quadratic curve, which passes by it. Between two of them is a point of the curve.
    bool operator==(const FontPoint&) const = default;
};
struct OutlineGlyph {
    int advance = 0;
    std::vector<std::vector<FontPoint>> contours;  // In font units, y up, with the inside on the right.
    // Colours of its own, in place of the contours where text shows them: straight sRGB pixels from the top, `pixelsPerEm` of the font in one em.
    // left and bottom are from the pen on the baseline, in pixels.
    struct Picture { int left = 0, bottom = 0, width = 0, height = 0; std::vector<std::uint8_t> rgba; };
    std::optional<Picture> picture{};
};
struct OutlineFont {
    std::string family;
    int unitsPerEm = 1024, ascender = 0, descender = 0;
    int pixelsPerEm = 0;                                // Of the pictures.
    std::vector<OutlineGlyph> glyphs;                    // The first stands for characters that the font lacks.
    std::map<std::uint32_t, std::uint32_t> characters;   // To glyphs.
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> kerning;  // Of glyphs.
};
std::string write(const OutlineFont&);  // Throws base::Error for what a font cannot hold.

// Where a grid of values crosses one half, or the edges of its texels when they are all 0 or 1. Corners in texels from the top left, y down,
// with the inside on the right.
std::vector<std::vector<std::array<float, 2>>> outline(const std::vector<float>& values, std::size_t width, std::size_t height);
}
