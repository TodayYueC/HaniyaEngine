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
    float x, y, scale;
    std::uint32_t span;
};
struct Placement {
    std::vector<PlacedGlyph> glyphs;
    std::vector<Line> lines;
    std::vector<Letter> letters;
    std::vector<Placed> objects;
    float left = 0, right = 0, bottom = 0, top = 0;
    std::size_t missing = 0;
};

// A glyph with colours: straight sRGB pixels, and where they are in em.
struct Picture {
    std::uint32_t width = 0, height = 0;
    float left = 0, top = 0;
    std::vector<std::uint8_t> pixels;
};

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
    bool layers = false, bitmaps = false;  // How it has colours.
    bool coloured() const { return layers || bitmaps; }
    float unit() const { return 1.f / static_cast<float>(hb_face_get_upem(hbFace)); }
    bool has(char32_t c) const {
        hb_codepoint_t glyph = 0;
        return hb_font_get_nominal_glyph(hbFont, c, &glyph) && glyph;
    }
    // Empty when the glyph has no colours, so that its outline counts.
    std::optional<Picture> picture(std::uint32_t glyph, float pixelsPerEm) const;
    ~Font();
};

// Places for rectangles, in rows from the top.
struct Page {
    bool coloured = false;
    std::uint32_t size = 0;
    std::vector<std::uint8_t> pixels;
    std::uint32_t shelfX = 0, shelfY = 0, shelfHeight = 0;
    std::uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::uint64_t version = 0;

    Page(bool coloured, std::uint32_t size);
    std::uint32_t depth() const { return coloured ? 4 : 1; }
    std::uint32_t margin() const { return coloured ? 16 : 1; }  // Smaller versions of a page mix what is close.
    bool room(std::uint32_t w, std::uint32_t h);  // Goes to the row where it fits.
    void grow();
    void put(const std::vector<std::uint8_t>& from, std::uint32_t w, std::uint32_t h);
};

struct Library::Impl {
    struct Glyph {
        std::uint32_t page = 0;
        std::uint16_t x = 0, y = 0, w = 0, h = 0;
        float left = 0, top = 0, width = 0, height = 0;  // em, from the pen
    };

    FT_Library library = nullptr;
    std::vector<std::unique_ptr<Font>> fonts;
    std::map<std::pair<FontId, std::uint32_t>, Glyph> glyphs;
    std::uint32_t first = 0, largest = 0;  // Sizes of pages.
    std::vector<Page> pages;
    std::uint64_t growth = 0;

    ~Impl() {
        fonts.clear();
        if (library)
            FT_Done_FreeType(library);
    }

    Result<const Glyph*> glyph(FontId id, std::uint32_t index);
    Status store(Glyph& glyph, bool coloured, std::uint32_t w, std::uint32_t h, const std::vector<std::uint8_t>& pixels);
    // Shapes, wraps and aligns text.
    Result<Placement> place(std::span<const Span> spans, FontId primary, const Style& style) const;
};
}
