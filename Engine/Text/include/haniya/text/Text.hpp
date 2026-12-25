#pragma once
// haniya_text (D-005): fonts, lines of text in any script, and atlases of glyphs: distance fields, and
// pictures for glyphs with colours of their own. FreeType, HarfBuzz, SheenBidi and libunibreak do not
// appear in this header.
#include <haniya/base/Result.hpp>

#include <array>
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

enum class Align : std::uint8_t { Left, Center, Right, Start, End };  // Start is where a paragraph begins: right for Arabic.
enum class Direction : std::uint8_t { Auto, LeftToRight, RightToLeft };  // Of a paragraph; Auto goes by its first letter.
enum class Baseline : std::uint8_t { Alphabetic, Top, Middle, Bottom };  // What of the lines is at y = 0.

struct Style {
    float size = 1;            // em height in text units (world units for render::Text)
    Align align = Align::Left;
    float lineHeight = 1.25f;  // distance between baselines, in em
    float maxWidth = 0;        // wrap lines longer than this (text units); 0 never wraps
    Baseline baseline = Baseline::Alphabetic;
    Direction direction = Direction::Auto;
    bool anywhere = false;     // A word that is wider than a line goes on in the next one.
    std::string language{};    // "ja", "zh-Hans": which of several forms a letter has, and where lines may break.
    bool operator==(const Style&) const = default;
};

// Text with a look of its own. All sizes are in em of the Style.
struct Span {
    std::string text;
    std::optional<FontId> font{};
    float scale = 1;
    float rise = 0;            // of its baseline
    float spacing = 0;         // more between characters
    std::optional<std::array<float, 4>> color{};  // linear, straight alpha
    std::string features{};    // of OpenType, such as "tnum, -liga"
    struct Object {            // Room for something else than text, which stands on the baseline.
        float width = 0, height = 0, depth = 0;  // depth is below the baseline
        bool operator==(const Object&) const = default;
    };
    struct Edge {              // Around the letters.
        float width = 0;
        std::array<float, 4> color{0, 0, 0, 1};
        bool operator==(const Edge&) const = default;
    };
    struct Shadow {
        float x = 0, y = 0, blur = 0;
        std::array<float, 4> color{0, 0, 0, 1};
        bool operator==(const Shadow&) const = default;
    };
    std::optional<Edge> edge{};      // Of labels. Letters with colours of their own have neither.
    std::optional<Shadow> shadow{};
    std::optional<Object> object{};  // Counts as one character; text is empty.
    bool operator==(const Span&) const = default;
};

// One glyph: its rectangle in text space (x right, y up; the first line's baseline is y = 0 and
// the alignment point is x = 0) and its rectangle in the atlas, in pixels. The atlas rectangle
// includes the distance-field spread, and so does the text-space one.
struct Quad {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::uint16_t ax = 0, ay = 0, aw = 0, ah = 0;
    FontId font = 0;
    std::uint32_t page = 0, span = 0;
    bool coloured = false;     // Its page has pictures, not distances.
};

// Characters are counted as in UTF-16, over all spans. What a reader sees as one letter is one Letter.
struct Letter {
    std::uint32_t at = 0, line = 0;
    float left = 0, right = 0;
    bool backwards = false;    // Read from right to left.
};
struct Line {
    std::uint32_t from = 0, to = 0;  // `to` is behind its last character, spaces at the end included and the newline not.
    float left = 0, right = 0, baseline = 0, top = 0, bottom = 0;
    bool backwards = false;    // Its paragraph begins at the right.
};
struct Placed {                // Where the object of a span is.
    std::uint32_t span = 0;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

struct Layout {
    std::vector<Quad> quads;
    // The line boxes: from the left of the widest line to its right, from the first line's
    // ascender to the last line's descender.
    float left = 0, right = 0, bottom = 0, top = 0;
    std::uint32_t lines = 0;
    std::size_t missing = 0;  // characters no font in the chain has; drawn as the primary font's .notdef
    std::vector<Placed> objects;
};
// What there is to know about the lines without any glyph being drawn.
struct Details {
    std::vector<Line> lines;
    std::vector<Letter> letters;  // In the order of the text.
    std::vector<Placed> objects;
    float left = 0, right = 0, bottom = 0, top = 0;
    std::size_t missing = 0;
};

// Text as curves, with the metrics of Layout. Commands are 0 move x y, 1 line x y, 2 quadratic
// (4 numbers), 3 cubic (6 numbers) and 4 close, in text space with y up.
struct Outline {
    struct Part {
        std::uint32_t span = 0;
        std::vector<double> commands;
    };
    struct Picture {           // A glyph with colours of its own: straight sRGB pixels, rows from the top.
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        std::uint32_t width = 0, height = 0, span = 0;
        std::vector<std::uint8_t> pixels;
    };
    std::vector<Part> parts;   // In the order of the lines, one after the other for as long as the span is the same.
    std::vector<Picture> pictures;
    float left = 0, right = 0, bottom = 0, top = 0;
    std::uint32_t lines = 0;
    std::size_t missing = 0;
};

// A page of the atlas as it is now: distances with one byte for each pixel or, when coloured, straight
// sRGB pictures with four. x0 to y1 is what changed since the last clean(); empty when x1 <= x0. Rows run
// from the top.
struct AtlasView {
    bool coloured = false;
    std::uint32_t width = 0, height = 0;
    std::span<const std::uint8_t> pixels;
    std::uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::uint64_t version = 0;  // increases whenever pixels change
};

class Library {
public:
    // Glyphs are rendered at `pixelsPerEm` with a distance spread of `spread` pixels, those with colours at `picturesPerEm`.
    static constexpr std::uint32_t pixelsPerEm = 48, spread = 8, picturesPerEm = 128;
    // How far an edge reaches at most, and a shadow gets soft: in em.
    static constexpr float widest = float(spread - 1) / pixelsPerEm;

    // A full page doubles its size while that stays within `largest`; then there is another page.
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

    // Lays out UTF-8 text; glyphs not yet in the atlas are rendered into it. Fails with counter.exhausted
    // when a glyph is larger than a page and value.invalid for bad UTF-8, fonts or numbers.
    Result<Layout> layout(std::string_view utf8, FontId font, const Style& style = {});
    Result<Layout> layout(std::span<const Span> spans, FontId font, const Style& style = {});

    // Whether that is valid, without doing it.
    Status validate(std::span<const Span> spans, FontId font, const Style& style = {}) const;

    // The same text as exact curves; the atlas is not touched. Pictures have `pixels` in one em of the style.
    Result<Outline> outline(std::span<const Span> spans, FontId font, const Style& style = {}, float pixels = picturesPerEm) const;
    // Where the lines and letters of it are.
    Result<Details> details(std::span<const Span> spans, FontId font, const Style& style = {}) const;

    std::size_t pages() const;
    AtlasView atlas(std::size_t page = 0) const;
    std::uint64_t growth() const;  // Changes when the size of a page does.
    void clean();  // all that changed has been uploaded
    std::size_t glyphs() const;

    struct Impl;

private:
    explicit Library(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}
