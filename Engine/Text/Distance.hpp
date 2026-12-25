#pragma once
// Private to Engine/Text: how far each pixel around a glyph is from its outline.
#include <ft2build.h>
#include <freetype/freetype.h>

#include <cstdint>
#include <vector>

namespace haniya::text {
// Rows from the top, one byte a pixel: 128 on the outline, more inside, 0 and 255 at `spread` pixels from it or farther.
struct DistanceField {
    std::uint32_t width = 0, height = 0;
    int left = 0, top = 0;  // Of the first pixel's outer corner from the pen, in pixels; up is positive.
    std::vector<std::uint8_t> pixels;
};
// Of an outline in 26.6 pixels. FreeType's own renderer does the same many times slower, which stops a game that shows new text.
DistanceField distanceField(const FT_Outline&, std::uint32_t spread);
}
