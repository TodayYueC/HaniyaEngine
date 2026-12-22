#pragma once
// Private to Engine/Text: the state behind Library.
#include <haniya/text/Text.hpp>

#include <ft2build.h>
#include <freetype/freetype.h>
#include <hb.h>

#include <map>

namespace haniya::text {
// Shaped glyphs with their positions in em; the first baseline is y = 0.
struct PlacedGlyph {
    FontId font;
    std::uint32_t glyph;
    float x, y, advance;
    std::size_t at;  // byte offset of the character it belongs to
};
struct Placement {
    std::vector<PlacedGlyph> glyphs;
    float left = 0, right = 0, bottom = 0, top = 0;
    std::uint32_t lines = 0;
    std::size_t missing = 0;
};

struct Library::Impl {
    struct Font {
        std::string name;
        std::vector<std::uint8_t> data;  // FreeType and HarfBuzz read from it
        FT_Face face = nullptr;
        hb_blob_t* blob = nullptr;
        hb_face_t* hbFace = nullptr;
        hb_font_t* hbFont = nullptr;
        std::vector<FontId> fallbacks;
        std::uint64_t fallbackVersion = 0;
        float ascender = 0, descender = 0;  // em
        ~Font() {
            if (hbFont)
                hb_font_destroy(hbFont);
            if (hbFace)
                hb_face_destroy(hbFace);
            if (blob)
                hb_blob_destroy(blob);
            if (face)
                FT_Done_Face(face);
        }
    };
    struct Glyph {
        std::uint16_t x = 0, y = 0, w = 0, h = 0;
        float left = 0, top = 0;  // bitmap offset from the pen, em
    };

    FT_Library library = nullptr;
    std::vector<std::unique_ptr<Font>> fonts;
    std::map<std::pair<FontId, std::uint32_t>, Glyph> glyphs;
    std::uint32_t size = 0, largest = 0;
    std::vector<std::uint8_t> pixels;
    std::uint32_t shelfX = 1, shelfY = 1, shelfHeight = 0;
    std::uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::uint64_t version = 0;

    ~Impl() {
        fonts.clear();
        if (library)
            FT_Done_FreeType(library);
    }

    bool grow();  // Doubles the atlas; glyphs keep their pixel positions.
    Result<const Glyph*> glyph(FontId id, std::uint32_t index);
    // The font in the chain of `primary` that has `c`, or nullopt.
    std::optional<FontId> fontFor(FontId primary, char32_t c) const;
    // Shapes, wraps and aligns text.
    Result<Placement> place(std::string_view text, FontId primary, const Style& style) const;
};
}
