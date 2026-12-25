#pragma once
// Private to Engine/Text: one paragraph, shaped. Lines are cut from it.
#include "Library.hpp"

struct _SBParagraph;

namespace haniya::text {
struct Character {
    char32_t c;
    std::uint32_t at;    // In UTF-16.
    std::uint32_t span;
};
bool blank(char32_t c);  // A space that may stand beyond the end of a line.

class Paragraph {
public:
    struct Glyph {
        std::uint32_t glyph, cluster;     // Character that it belongs to.
        float advance, x, y;              // em
        bool joined;                      // Looks different when a line begins there.
    };
    // Characters that are shaped together.
    struct Run {
        std::uint32_t from = 0, to = 0;
        FontId font = 0;
        std::uint8_t level = 0;           // Odd when read from right to left.
        std::vector<Glyph> glyphs;        // From left to right.
    };
    Paragraph(const Library::Impl& library, std::span<const Character> characters, std::span<const Span> spans, FontId primary, const Style& style);
    ~Paragraph();
    Paragraph(const Paragraph&) = delete;

    bool backwards() const { return base_ & 1; }
    std::size_t missing() const { return missing_; }
    // Where the line that begins there ends: `to` with the spaces behind it, `shown` without.
    struct Cut { std::uint32_t to, shown; };
    Cut cut(std::uint32_t from, float width) const;
    // The runs of a part, from left to right.
    std::vector<Run> visual(std::uint32_t from, std::uint32_t to) const;
    bool letter(std::uint32_t i) const { return !i || i >= characters_.size() || letters_[i]; }  // A letter begins there.

private:
    void levels(const Style& style);
    void breaks(const Style& style);
    std::vector<FontId> fonts(FontId primary);
    void runs(const std::vector<FontId>& fonts);
    std::vector<Glyph> shape(const Run& run) const;
    Run part(const Run& run, std::uint32_t from, std::uint32_t to) const;
    const Span& spanOf(std::uint32_t i) const { return spans_[characters_[i].span]; }

    const Library::Impl& library_;
    std::span<const Character> characters_;
    std::span<const Span> spans_;
    std::vector<char32_t> text_;
    hb_language_t language_{};
    std::uint8_t base_ = 0;
    const _SBParagraph* bidi_ = nullptr;     // Null when all goes from left to right.
    std::vector<std::uint8_t> levels_;
    std::vector<char> breaks_, letters_;     // Behind and before a character.
    std::vector<char> unsafe_;               // Lines that begin there need another shape.
    std::vector<float> advances_;
    std::vector<Run> runs_;
    std::size_t missing_ = 0;
    bool anywhere_ = false;
};
}
