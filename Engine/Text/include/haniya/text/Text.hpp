#pragma once
// haniya_text (D-005): fonts, shaping and a signed-distance-field glyph atlas. FreeType reads
// fonts and renders SDF glyphs; HarfBuzz shapes runs (kerning, ligatures, marks). Neither appears
// in this header.
#include <haniya/base/Result.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::text {
using base::Error;
using base::ErrorCode;
template<class T> using Result = base::Result<T>;
using Status = std::optional<Error>;
using FontId = std::uint32_t;

enum class Align : std::uint8_t { Left, Center, Right };
enum class Baseline : std::uint8_t { Alphabetic, Top, Middle, Bottom };  // What of the lines is at y = 0.

struct Style {
    float size = 1;            // em height in text units (world units for render::Text)
    Align align = Align::Left;
    float lineHeight = 1.25f;  // distance between baselines, in em
    float maxWidth = 0;        // wrap lines longer than this (text units); 0 never wraps
    Baseline baseline = Baseline::Alphabetic;
};

// One glyph: its rectangle in text space (x right, y up; the first line's baseline is y = 0 and
// the alignment point is x = 0) and its rectangle in the atlas, in pixels. The atlas rectangle
// includes the distance-field spread, and so does the text-space one.
struct Quad {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::uint16_t ax = 0, ay = 0, aw = 0, ah = 0;
    FontId font = 0;
};

struct Layout {
    std::vector<Quad> quads;
    // The line boxes: from the left of the widest line to its right, from the first line's
    // ascender to the last line's descender.
    float left = 0, right = 0, bottom = 0, top = 0;
    std::uint32_t lines = 0;
    std::size_t missing = 0;  // characters no font in the chain has; drawn as the primary font's .notdef
};

// Text as curves, with the metrics of Layout. Commands are 0 move x y, 1 line x y, 2 quadratic
// (4 numbers), 3 cubic (6 numbers) and 4 close, in text space with y up.
struct Outline {
    std::vector<double> commands;
    float left = 0, right = 0, bottom = 0, top = 0;
    std::uint32_t lines = 0;
    std::size_t missing = 0;
};

// The atlas as it is now. `dirty` is the pixel rectangle changed since the last clean(); empty
// when x1 <= x0. Rows run from the top.
struct AtlasView {
    std::uint32_t width = 0, height = 0;
    std::span<const std::uint8_t> pixels;
    std::uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::uint64_t version = 0;  // increases whenever pixels change
};

class Library {
public:
    // Glyphs are rendered at `pixelsPerEm` with a distance spread of `spread` pixels.
    static constexpr std::uint32_t pixelsPerEm = 48, spread = 8;

    // A full atlas doubles its size while that stays within `largest`.
    static Result<std::unique_ptr<Library>> create(std::uint32_t atlasSize = 2048, std::uint32_t largest = 0);
    ~Library();
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    // A TrueType or OpenType font file. Fails with input.corrupt when FreeType cannot read it.
    // `face` picks one font of a collection.
    Result<FontId> load(std::vector<std::uint8_t> data, std::string name, std::uint32_t face = 0);
    Result<FontId> loadFile(const std::string& path);
    // Fonts tried, in order, for characters `font` lacks.
    Status fallbacks(FontId font, std::vector<FontId> chain);
    std::uint64_t fallbackVersion(FontId font) const;
    std::string name(FontId font) const;
    std::size_t fonts() const;

    // Shapes and lays out UTF-8 text; glyphs not yet in the atlas are rendered into it. Fails with
    // counter.exhausted when the atlas is full and value.invalid for bad UTF-8 or font ids.
    Result<Layout> layout(std::string_view utf8, FontId font, const Style& style = {});

    // The same text as exact curves; the atlas is not touched.
    Result<Outline> outline(std::string_view utf8, FontId font, const Style& style = {}) const;

    AtlasView atlas() const;
    void clean();  // the dirty rectangle has been uploaded
    std::size_t glyphs() const;

    struct Impl;

private:
    explicit Library(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}
