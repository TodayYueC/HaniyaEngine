// Puts the lines of all paragraphs below each other, and says where every letter is.
#include "Paragraph.hpp"

#include <haniya/base/Utf8.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace haniya::text {
namespace {
// All that Unicode ends a line or a paragraph with.
bool newline(char32_t c) { return (c >= '\n' && c <= '\r') || c == 0x85 || c == 0x2029 || c == 0x2028 || (c >= 0x1c && c <= 0x1e); }

Status check(const std::vector<std::unique_ptr<Font>>& fonts, std::span<const Span> spans, FontId primary, const Style& s) {
    const auto wrong = [](std::string what) { return Error{ErrorCode::InvalidValue, "text.layout", std::move(what)}; };
    if (primary >= fonts.size()) return wrong("unknown font " + std::to_string(primary));
    if (!std::isfinite(s.size) || !std::isfinite(s.lineHeight) || !std::isfinite(s.maxWidth) || !(s.size > 0) || !(s.lineHeight > 0) || !(s.maxWidth >= 0))
        return wrong("expected finite positive size and line height, and finite nonnegative maxWidth");
    for (std::size_t i = 0; i < spans.size(); ++i) {
        const auto& x = spans[i];
        const auto at = "span " + std::to_string(i) + ": ";
        if (x.font && *x.font >= fonts.size()) return wrong(at + "unknown font " + std::to_string(*x.font));
        if (!std::isfinite(x.scale) || !(x.scale > 0) || !std::isfinite(x.rise) || !std::isfinite(x.spacing)) return wrong(at + "expected a finite positive size, and finite rise and spacing");
        if (x.edge && !(x.edge->width >= 0 && x.edge->width <= Library::widest * x.scale))
            return wrong(at + "an outline can be up to " + std::to_string(Library::widest) + " of the size wide, as far as the stored distances reach; CanvasTexture.strokeText has no such end");
        if (x.shadow && !(std::isfinite(x.shadow->x) && std::isfinite(x.shadow->y) && x.shadow->blur >= 0 && x.shadow->blur <= Library::widest * x.scale))
            return wrong(at + "a shadow can be soft over up to " + std::to_string(Library::widest) + " of the size, as far as the stored distances reach");
        if (const auto& o = x.object; o && (!std::isfinite(o->width) || !std::isfinite(o->height) || !std::isfinite(o->depth) || o->width < 0)) return wrong(at + "expected finite sizes and a width that is not negative");
        for (std::size_t from = 0; from < x.features.size();) {
            const auto end = std::min(x.features.find(',', from), x.features.size());
            hb_feature_t f{};
            if (!hb_feature_from_string(x.features.data() + from, int(end - from), &f)) return wrong(at + "\"" + x.features.substr(from, end - from) + "\" is not an OpenType feature such as \"tnum\" or \"-liga\"");
            from = end + 1;
        }
    }
    return {};
}

// How far a line reaches from its baseline, and how much room it takes.
struct Reach {
    float up = 0, down = 0;    // Of the letters; down is below 0.
    float above = 0, below = 0;
    bool any = false;
    void add(float u, float d, float height) {
        const float more = (height - (u - d)) / 2;
        if (!any) up = u, down = d, above = u + more, below = d - more, any = true;
        else up = std::max(up, u), down = std::min(down, d), above = std::max(above, u + more), below = std::min(below, d - more);
    }
};

// All spans as one text.
Result<std::vector<Character>> decoded(std::span<const Span> spans) {
    std::vector<Character> all;
    std::uint32_t utf16 = 0;
    std::size_t bytes = 0;
    for (std::uint32_t s = 0; s < spans.size(); ++s) {
        if (spans[s].object) {
            all.push_back({0xfffc, utf16++, s});
            continue;
        }
        const std::string_view text = spans[s].text;
        for (std::size_t at = 0; at < text.size();) {
            const auto start = at;
            const auto c = base::decodeUtf8(text, at);
            if (!c) return Error{ErrorCode::InvalidValue, "text.layout", "malformed UTF-8 at byte " + std::to_string(bytes + start)};
            all.push_back({*c, utf16, s});
            utf16 += *c > 0xffff ? 2 : 1;
        }
        bytes += text.size();
    }
    return all;
}
std::uint32_t after(const Character& c) { return c.at + (c.c > 0xffff ? 2 : 1); }
}

Status Library::validate(std::span<const Span> spans, FontId primary, const Style& style) const {
    if (auto error = check(impl_->fonts, spans, primary, style)) return error;
    auto all = decoded(spans);
    if (auto* error = std::get_if<Error>(&all)) return *error;
    return {};
}

Result<Placement> Library::Impl::place(std::span<const Span> spans, FontId primary, const Style& style) const {
    if (auto error = check(fonts, spans, primary, style)) return *error;
    auto text = decoded(spans);
    if (auto* error = std::get_if<Error>(&text)) return *error;
    const auto& all = std::get<std::vector<Character>>(text);
    const auto utf16 = all.empty() ? 0 : after(all.back());

    Placement out;
    const float wrap = style.maxWidth / style.size;  // em
    float baseline = 0, below = 0;
    const auto reachOf = [&](Reach& reach, const Span* s) {
        if (s && s->object) {
            const float up = s->rise + s->object->height, down = s->rise - s->object->depth;
            return reach.add(up, down, up - down);
        }
        const auto& font = *fonts[s ? s->font.value_or(primary) : primary];
        const float scale = s ? s->scale : 1, rise = s ? s->rise : 0;
        reach.add(font.ascender * scale + rise, font.descender * scale + rise, style.lineHeight * scale);
    };
    const auto put = [&](const Paragraph& p, std::span<const Character> chars, std::uint32_t from, Paragraph::Cut cut) {
        const auto number = std::uint32_t(out.lines.size());
        const auto place = [&](std::uint32_t i) { return i < chars.size() ? chars[i].at : chars.empty() ? 0 : after(chars.back()); };
        const auto firstGlyph = out.glyphs.size(), firstObject = out.objects.size();
        Reach reach;
        for (auto i = from; i < cut.shown; ++i) if (i == from || chars[i].span != chars[i - 1].span) reachOf(reach, &spans[chars[i].span]);
        if (!reach.any) reachOf(reach, from < chars.size() ? &spans[chars[from].span] : nullptr);

        float pen = 0, left = std::numeric_limits<float>::max(), right = std::numeric_limits<float>::lowest();
        std::vector<std::pair<float, float>> where(cut.to - from, {-1.f, -1.f});  // Of each character that begins a glyph.
        std::vector<char> turned(cut.to - from, p.backwards());
        for (const auto& run : p.visual(from, cut.shown)) {
            for (const auto& g : run.glyphs) {
                const auto& c = chars[g.cluster];
                const auto& span = spans[c.span];
                if (span.object) {
                    out.objects.push_back({c.span, pen, span.rise - span.object->depth, pen + g.advance, span.rise + span.object->height});
                } else if (!blank(c.c)) {
                    out.glyphs.push_back({run.font, g.glyph, pen + g.x, g.y + span.rise, span.scale, c.span});
                }
                if (!blank(c.c)) left = std::min(left, pen), right = std::max(right, pen + g.advance);
                auto& at = where[g.cluster - from];
                at = at.second < 0 ? std::pair{pen, pen + g.advance} : std::pair{std::min(at.first, pen), std::max(at.second, pen + g.advance)};
                pen += g.advance;
            }
            std::fill(turned.begin() + (run.from - from), turned.begin() + (run.to - from), char(run.level));
        }
        if (cut.to < chars.size() && cut.shown > from && chars[cut.shown - 1].c == 0xad && !p.backwards() && !out.glyphs.empty()) {  // A word that was divided.
            const auto last = out.glyphs.back();
            const auto* font = fonts[last.font]->hbFont;
            hb_codepoint_t glyph = 0;
            if (hb_font_get_nominal_glyph(const_cast<hb_font_t*>(font), '-', &glyph)) {
                const auto& span = spans[last.span];
                out.glyphs.push_back({last.font, glyph, pen, span.rise, span.scale, last.span});
                right = pen += float(hb_font_get_glyph_h_advance(fonts[last.font]->hbFont, glyph)) * fonts[last.font]->unit() * span.scale;
            }
        }
        if (left > right) left = right = 0;
        else if (p.backwards()) right = pen;  // Spaces at the start push the text in.
        else left = 0;
        const auto align = style.align == Align::Start ? (p.backwards() ? Align::Right : Align::Left) : style.align == Align::End ? (p.backwards() ? Align::Left : Align::Right) : style.align;
        const float offset = align == Align::Left ? -left : align == Align::Center ? -(left + right) / 2 : -right;

        // Letters that share a glyph share its width; spaces beyond the end have none.
        const float end = p.backwards() ? left : right;
        for (auto i = from; i < cut.to;) {
            auto next = i + 1;
            while (next < cut.to && where[next - from].second < 0 && next < cut.shown) ++next;  // All of one glyph.
            std::uint32_t count = 0, k = 0;
            for (auto j = i; j < next; ++j) count += p.letter(j) || j == i;
            auto [x0, x1] = where[i - from];
            if (x1 < 0) x0 = x1 = end;
            const bool backwards = turned[i - from];
            const float width = (x1 - x0) / float(count);
            for (auto j = i; j < next; ++j) {
                if (!p.letter(j) && j != i) continue;
                const float a = backwards ? x1 - width * float(k + 1) : x0 + width * float(k);
                out.letters.push_back({chars[j].at, number, a + offset, a + width + offset, backwards});
                ++k;
            }
            i = next;
        }
        if (number) baseline -= reach.above - below;
        below = reach.below;
        for (auto i = firstGlyph; i < out.glyphs.size(); ++i) out.glyphs[i].x += offset, out.glyphs[i].y += baseline;
        for (auto i = firstObject; i < out.objects.size(); ++i) {
            auto& o = out.objects[i];
            o.x0 += offset, o.x1 += offset, o.y0 += baseline, o.y1 += baseline;
        }
        const Line line{place(from), place(cut.to), left + offset, right + offset, baseline, baseline + reach.up, baseline + reach.down, p.backwards()};
        out.left = number ? std::min(out.left, line.left) : line.left, out.right = number ? std::max(out.right, line.right) : line.right;
        out.top = number ? std::max(out.top, line.top) : line.top, out.bottom = number ? std::min(out.bottom, line.bottom) : line.bottom;
        out.lines.push_back(line);
    };
    for (std::size_t from = 0;;) {
        auto to = from;
        while (to < all.size() && !newline(all[to].c)) ++to;
        const auto chars = std::span(all).subspan(from, to - from);
        const Paragraph p(*this, chars, spans, primary, style);
        out.missing += p.missing();
        std::uint32_t at = 0;
        do {
            const auto cut = p.cut(at, wrap);
            put(p, chars, at, cut);
            if (chars.empty()) {  // An empty line is where its newline is.
                auto& line = out.lines.back();
                line.from = line.to = to < all.size() ? all[to].at : utf16;
            }
            at = cut.to;
        } while (at < chars.size());
        if (to >= all.size()) break;
        from = to + (all[to].c == '\r' && to + 1 < all.size() && all[to + 1].c == '\n' ? 2 : 1);
    }
    if (style.baseline != Baseline::Alphabetic) {
        const float by = style.baseline == Baseline::Top ? out.top : style.baseline == Baseline::Bottom ? out.bottom : (out.top + out.bottom) / 2;
        for (auto& g : out.glyphs) g.y -= by;
        for (auto& l : out.lines) l.baseline -= by, l.top -= by, l.bottom -= by;
        for (auto& o : out.objects) o.y0 -= by, o.y1 -= by;
        out.top -= by, out.bottom -= by;
    }
    return out;
}
}
