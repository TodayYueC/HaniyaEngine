#include "Library.hpp"

#include <algorithm>
#include <cmath>

namespace haniya::text {
namespace {
// Decodes one UTF-8 code point at `at`, advancing it; nullopt on malformed input.
std::optional<char32_t> decode(std::string_view s, std::size_t& at) {
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(s[i]); };
    const unsigned char lead = byte(at);
    std::size_t length = lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : (lead >> 3) == 30 ? 4 : 0;
    if (length == 0 || at + length > s.size())
        return std::nullopt;
    char32_t c = length == 1 ? lead : lead & (0x7f >> length);
    for (std::size_t i = 1; i < length; ++i) {
        if ((byte(at + i) >> 6) != 2)
            return std::nullopt;
        c = (c << 6) | (byte(at + i) & 0x3f);
    }
    static constexpr char32_t least[5] = {0, 0, 0x80, 0x800, 0x10000};
    if (c < least[length] || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff))
        return std::nullopt;
    at += length;
    return c;
}

// Characters after which (or before which, for ideographs) a line may break.
bool ideograph(char32_t c) {
    return (c >= 0x2e80 && c <= 0x9fff) || (c >= 0xac00 && c <= 0xd7af) || (c >= 0xf900 && c <= 0xfaff) || (c >= 0xff00 && c <= 0xffef) ||
           (c >= 0x20000 && c <= 0x3ffff);
}
bool space(char32_t c) { return c == ' ' || c == '\t' || c == 0x3000; }
}

std::optional<FontId> Library::Impl::fontFor(FontId primary, char32_t c) const {
    if (FT_Get_Char_Index(fonts[primary]->face, c))
        return primary;
    for (auto f : fonts[primary]->fallbacks)
        if (FT_Get_Char_Index(fonts[f]->face, c))
            return f;
    return std::nullopt;
}

Result<Placement> Library::Impl::place(std::string_view text, FontId primary, const Style& style) const {
    const auto& d = *this;
    if (primary >= d.fonts.size())
        return Error{ErrorCode::InvalidValue, "text.layout", "unknown font " + std::to_string(primary)};
    if (!std::isfinite(style.size) || !std::isfinite(style.lineHeight) || !std::isfinite(style.maxWidth) ||
        !(style.size > 0) || !(style.lineHeight > 0) || !(style.maxWidth >= 0))
        return Error{ErrorCode::InvalidValue, "text.layout", "expected finite positive size and line height, and finite nonnegative maxWidth"};
    Placement out;
    const auto& main = *d.fonts[primary];
    const float wrap = style.maxWidth / style.size;  // em
    std::vector<std::vector<PlacedGlyph>> lines;
    std::vector<float> widths;

    std::size_t paragraphStart = 0;
    while (paragraphStart <= text.size()) {
        const auto newline = text.find('\n', paragraphStart);
        const auto paragraph = text.substr(paragraphStart, newline == std::string_view::npos ? std::string_view::npos : newline - paragraphStart);
        // Characters with their fonts, and runs of one font for shaping.
        struct Char {
            char32_t c;
            std::size_t at;
            FontId font;
        };
        std::vector<Char> chars;
        for (std::size_t at = 0; at < paragraph.size();) {
            const std::size_t start = at;
            auto c = decode(paragraph, at);
            if (!c)
                return Error{ErrorCode::InvalidValue, "text.layout", "malformed UTF-8 at byte " + std::to_string(paragraphStart + start)};
            auto font = d.fontFor(primary, *c);
            if (!font) {
                if (!space(*c) && *c >= 0x20)
                    ++out.missing;
                font = space(*c) && !chars.empty() ? chars.back().font : primary;
            }
            chars.push_back({*c, start, *font});
        }
        std::vector<PlacedGlyph> placed;
        float pen = 0;
        hb_buffer_t* buffer = hb_buffer_create();
        for (std::size_t i = 0; i < chars.size();) {
            std::size_t j = i + 1;
            while (j < chars.size() && chars[j].font == chars[i].font)
                ++j;
            const std::size_t from = chars[i].at, to = j < chars.size() ? chars[j].at : paragraph.size();
            hb_buffer_clear_contents(buffer);
            hb_buffer_add_utf8(buffer, paragraph.data(), static_cast<int>(paragraph.size()), static_cast<unsigned>(from),
                               static_cast<int>(to - from));
            hb_buffer_guess_segment_properties(buffer);
            auto& font = *d.fonts[chars[i].font];
            hb_shape(font.hbFont, buffer, nullptr, 0);
            unsigned count = 0;
            const auto* infos = hb_buffer_get_glyph_infos(buffer, &count);
            const auto* positions = hb_buffer_get_glyph_positions(buffer, &count);
            const float upem = static_cast<float>(font.face->units_per_EM);
            for (unsigned g = 0; g < count; ++g) {
                placed.push_back({chars[i].font, infos[g].codepoint, pen + static_cast<float>(positions[g].x_offset) / upem,
                                  static_cast<float>(positions[g].y_offset) / upem, static_cast<float>(positions[g].x_advance) / upem,
                                  infos[g].cluster});
                pen += static_cast<float>(positions[g].x_advance) / upem;
            }
            i = j;
        }
        hb_buffer_destroy(buffer);

        // Greedy wrapping at spaces and around ideographs.
        auto charAt = [&](std::size_t at) {
            auto it = std::lower_bound(chars.begin(), chars.end(), at, [](const Char& c, std::size_t a) { return c.at < a; });
            return it != chars.end() && it->at == at ? it->c : U'\0';
        };
        auto breakBefore = [&](std::size_t g) {  // may a line start at glyph g?
            if (g == 0 || placed[g].at == placed[g - 1].at)
                return false;
            const char32_t c = charAt(placed[g].at), previous = charAt(placed[g - 1].at);
            return (space(previous) && !space(c)) || ideograph(c) || ideograph(previous);
        };
        std::size_t lineStart = 0;
        while (lineStart < placed.size() || (lineStart == 0 && placed.empty())) {
            std::size_t end = placed.size();
            // A wrapped line starts where its first glyph's pen was.
            const float origin = lineStart && lineStart < placed.size() ? placed[lineStart].x : 0.0f;
            if (wrap > 0) {
                std::size_t lastBreak = 0;
                for (std::size_t g = lineStart; g < placed.size(); ++g) {
                    if (g > lineStart && breakBefore(g))
                        lastBreak = g;
                    const float right = placed[g].x + placed[g].advance - origin;
                    if (right > wrap && !space(charAt(placed[g].at)) && lastBreak > lineStart) {
                        end = lastBreak;
                        break;
                    }
                }
            }
            std::vector<PlacedGlyph> line(placed.begin() + static_cast<std::ptrdiff_t>(lineStart), placed.begin() + static_cast<std::ptrdiff_t>(end));
            for (auto& p : line)
                p.x -= origin;
            float width = 0;
            for (const auto& p : line)
                if (!space(charAt(p.at)))
                    width = std::max(width, p.x + p.advance);
            lines.push_back(std::move(line));
            widths.push_back(width);
            if (placed.empty())
                break;
            lineStart = end;
            while (lineStart < placed.size() && space(charAt(placed[lineStart].at)))
                ++lineStart;  // spaces at a wrap point are dropped
        }
        if (newline == std::string_view::npos)
            break;
        paragraphStart = newline + 1;
    }

    // Place lines: baselines go down by lineHeight, each line aligned on x = 0.
    out.lines = static_cast<std::uint32_t>(lines.size());
    for (std::size_t l = 0; l < lines.size(); ++l) {
        const float width = widths[l];
        const float offset = style.align == Align::Left ? 0 : style.align == Align::Center ? -width / 2 : -width;
        out.left = l == 0 ? offset : std::min(out.left, offset);
        out.right = l == 0 ? offset + width : std::max(out.right, offset + width);
        const float baseline = -static_cast<float>(l) * style.lineHeight;
        for (auto& p : lines[l]) {
            p.x += offset;
            p.y += baseline;
            out.glyphs.push_back(p);
        }
    }
    out.top = main.ascender;
    out.bottom = -static_cast<float>(lines.empty() ? 0 : lines.size() - 1) * style.lineHeight + main.descender;
    if (style.baseline != Baseline::Alphabetic) {
        const float at = style.baseline == Baseline::Top ? out.top : style.baseline == Baseline::Bottom ? out.bottom : (out.top + out.bottom) / 2;
        for (auto& p : out.glyphs) p.y -= at;
        out.top -= at, out.bottom -= at;
    }
    return out;
}
}
