#include "Paragraph.hpp"

#include <SheenBidi/SheenBidi.h>
#include <graphemebreak.h>
#include <linebreak.h>

#include <algorithm>
#include <iterator>

namespace haniya::text {
namespace {
bool objectAt(const Span& s) { return s.object.has_value(); }

// Characters that say how others look and have no look of their own.
bool ignorable(char32_t c) {
    return c == 0xad || c == 0x34f || c == 0x61c || (c >= 0x200b && c <= 0x200f) || (c >= 0x202a && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) ||
           (c >= 0xfe00 && c <= 0xfe0f) || c == 0xfeff || (c >= 0xe0000 && c <= 0xe0fff);
}
// Shown as a picture unless the text says otherwise: Emoji_Presentation of Unicode, below U+10000 by the list.
bool picture(char32_t c) {
    constexpr char32_t list[][2]{{0x231a, 0x231b}, {0x23e9, 0x23ec}, {0x23f0, 0x23f0}, {0x23f3, 0x23f3}, {0x25fd, 0x25fe}, {0x2614, 0x2615}, {0x2648, 0x2653},
                                 {0x267f, 0x267f}, {0x2693, 0x2693}, {0x26a1, 0x26a1}, {0x26aa, 0x26ab}, {0x26bd, 0x26be}, {0x26c4, 0x26c5}, {0x26ce, 0x26ce},
                                 {0x26d4, 0x26d4}, {0x26ea, 0x26ea}, {0x26f2, 0x26f3}, {0x26f5, 0x26f5}, {0x26fa, 0x26fa}, {0x26fd, 0x26fd}, {0x2705, 0x2705},
                                 {0x270a, 0x270b}, {0x2728, 0x2728}, {0x274c, 0x274c}, {0x274e, 0x274e}, {0x2753, 0x2755}, {0x2757, 0x2757}, {0x2795, 0x2797},
                                 {0x27b0, 0x27b0}, {0x27bf, 0x27bf}, {0x2b1b, 0x2b1c}, {0x2b50, 0x2b50}, {0x2b55, 0x2b55}, {0x1f000, 0x1faff}};
    return std::ranges::any_of(list, [&](const auto& r) { return c >= r[0] && c <= r[1]; });
}
bool turns(char32_t c) {  // May be read from right to left, or makes others so.
    return (c >= 0x590 && c <= 0x8ff) || c == 0x200f || (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069) || (c >= 0xfb1d && c <= 0xfdff) ||
           (c >= 0xfe70 && c <= 0xfefe) || (c >= 0x10800 && c <= 0x10fff) || (c >= 0x1e800 && c <= 0x1efff);
}
}

bool blank(char32_t c) { return c == ' ' || c == '\t' || c == 0x3000 || c == 0x1680 || (c >= 0x2000 && c <= 0x200b && c != 0x2007) || c == 0x205f; }

Paragraph::Paragraph(const Library::Impl& library, std::span<const Character> characters, std::span<const Span> spans, FontId primary, const Style& style)
    : library_(library), characters_(characters), spans_(spans), language_(style.language.empty() ? HB_LANGUAGE_INVALID : hb_language_from_string(style.language.c_str(), -1)),
      anywhere_(style.anywhere) {
    text_.reserve(characters.size());
    for (const auto& c : characters) text_.push_back(c.c);
    levels(style);
    breaks(style);
    runs(fonts(primary));
}
Paragraph::~Paragraph() { if (bidi_) SBParagraphRelease(bidi_); }

void Paragraph::levels(const Style& style) {
    base_ = style.direction == Direction::RightToLeft;
    levels_.assign(text_.size(), base_);
    if (text_.empty() || (!base_ && std::ranges::none_of(text_, turns))) return;
    const SBCodepointSequence all{SBStringEncodingUTF32, text_.data(), text_.size()};
    const auto algorithm = SBAlgorithmCreate(&all);
    bidi_ = SBAlgorithmCreateParagraph(algorithm, 0, text_.size(), style.direction == Direction::Auto ? SBLevel(SBLevelDefaultLTR) : SBLevel(base_));
    SBAlgorithmRelease(algorithm);
    base_ = SBParagraphGetBaseLevel(bidi_);
    std::copy_n(SBParagraphGetLevelsPtr(bidi_), text_.size(), levels_.begin());
}

void Paragraph::breaks(const Style& style) {
    breaks_.resize(text_.size()), letters_.assign(text_.size(), 1);
    if (text_.empty()) return;
    const auto* text = reinterpret_cast<const utf32_t*>(text_.data());
    set_linebreaks_utf32(text, text_.size(), style.language.c_str(), breaks_.data());
    std::vector<char> graphemes(text_.size());
    set_graphemebreaks_utf32(text, text_.size(), style.language.c_str(), graphemes.data());
    for (std::size_t i = 1; i < text_.size(); ++i) letters_[i] = graphemes[i - 1] == GRAPHEMEBREAK_BREAK;
}

// For each letter the first font that has all of it.
std::vector<FontId> Paragraph::fonts(FontId primary) {
    std::vector<FontId> out(text_.size(), primary);
    for (std::size_t from = 0, to = 0; from < text_.size(); from = to) {
        for (to = from + 1; to < text_.size() && !letters_[to];) ++to;
        const auto own = spanOf(std::uint32_t(from)).font.value_or(primary);
        const auto letter = std::span(text_).subspan(from, to - from);
        const auto& chain = library_.fonts[own]->fallbacks;
        const bool plain = std::ranges::find(letter, char32_t(0xfe0e)) != letter.end();
        const bool coloured = !plain && (picture(letter[0]) || std::ranges::find(letter, char32_t(0xfe0f)) != letter.end());
        std::optional<FontId> found;
        const auto look = [&](std::size_t count, bool pictures) {  // How many of its characters the font needs.
            for (std::size_t i = 0; i <= chain.size() && !found; ++i) {
                const auto id = i ? chain[i - 1] : own;
                const auto& font = *library_.fonts[id];
                if ((!pictures || font.coloured()) && std::ranges::all_of(letter.first(count), [&](char32_t c) { return ignorable(c) || font.has(c); })) found = id;
            }
        };
        if (coloured) look(letter.size(), true), look(1, true);
        look(letter.size(), false), look(1, false);
        const bool shown = letter[0] >= 0x20 && !blank(letter[0]) && !ignorable(letter[0]) && !objectAt(spanOf(std::uint32_t(from)));
        if (!found && shown) ++missing_;
        std::fill(out.begin() + std::ptrdiff_t(from), out.begin() + std::ptrdiff_t(to), found.value_or(own));
    }
    return out;
}

void Paragraph::runs(const std::vector<FontId>& fonts) {
    std::vector<std::uint32_t> scripts(text_.size());
    if (std::ranges::any_of(text_, [](char32_t c) { return c >= 0x370; })) {
        const SBCodepointSequence all{SBStringEncodingUTF32, text_.data(), text_.size()};
        const auto locator = SBScriptLocatorCreate();
        SBScriptLocatorLoadCodepoints(locator, &all);
        const auto* agent = SBScriptLocatorGetAgent(locator);
        while (SBScriptLocatorMoveNext(locator)) std::fill_n(scripts.begin() + std::ptrdiff_t(agent->offset), agent->length, std::uint32_t(agent->script));
        SBScriptLocatorRelease(locator);
    }
    const auto together = [&](std::uint32_t a, std::uint32_t b) {
        if (fonts[a] != fonts[b] || levels_[a] != levels_[b] || scripts[a] != scripts[b]) return false;
        const auto &x = spanOf(a), &y = spanOf(b);
        return characters_[a].span == characters_[b].span || (!objectAt(x) && !objectAt(y) && x.scale == y.scale && x.rise == y.rise && x.spacing == y.spacing && x.features == y.features);
    };
    advances_.assign(text_.size(), 0), unsafe_.assign(text_.size() + 1, 0);
    for (std::uint32_t from = 0, to = 0; from < text_.size(); from = to) {
        for (to = from + 1; to < text_.size() && together(to - 1, to);) ++to;
        Run run{from, to, fonts[from], levels_[from], {}};
        run.glyphs = shape(run);
        std::vector<char> begins(to - from);
        for (const auto& g : run.glyphs) advances_[g.cluster] += g.advance, unsafe_[g.cluster] = char(unsafe_[g.cluster] || g.joined), begins[g.cluster - from] = 1;
        for (auto i = from; i < to; ++i) if (!begins[i - from]) unsafe_[i] = 1;  // Inside of a glyph.
        runs_.push_back(std::move(run));
    }
}

std::vector<Paragraph::Glyph> Paragraph::shape(const Run& run) const {
    const auto& span = spanOf(run.from);
    if (span.object) return {{0, run.from, span.object->width, 0, 0, false}};
    const auto& font = *library_.fonts[run.font];
    hb_buffer_t* buffer = hb_buffer_create();
    hb_buffer_set_cluster_level(buffer, HB_BUFFER_CLUSTER_LEVEL_MONOTONE_GRAPHEMES);
    hb_buffer_add_utf32(buffer, reinterpret_cast<const std::uint32_t*>(text_.data()), int(text_.size()), run.from, int(run.to - run.from));
    hb_buffer_guess_segment_properties(buffer);
    hb_buffer_set_direction(buffer, run.level & 1 ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
    if (language_ != HB_LANGUAGE_INVALID) hb_buffer_set_language(buffer, language_);
    std::vector<hb_feature_t> features;
    if (span.spacing != 0)
        for (const auto tag : {HB_TAG('l', 'i', 'g', 'a'), HB_TAG('c', 'l', 'i', 'g')}) features.push_back({tag, 0, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END});
    for (std::size_t at = 0; at < span.features.size();) {
        const auto end = std::min(span.features.find(',', at), span.features.size());
        hb_feature_t f{};
        if (hb_feature_from_string(span.features.data() + at, int(end - at), &f)) features.push_back(f);
        at = end + 1;
    }
    hb_shape(font.hbFont, buffer, features.data(), unsigned(features.size()));
    unsigned count = 0;
    const auto* infos = hb_buffer_get_glyph_infos(buffer, &count);
    const auto* positions = hb_buffer_get_glyph_positions(buffer, nullptr);
    const float unit = font.unit() * span.scale;
    std::vector<Glyph> out(count);
    for (unsigned i = 0; i < count; ++i)
        out[i] = {infos[i].codepoint, infos[i].cluster, float(positions[i].x_advance) * unit, float(positions[i].x_offset) * unit, float(positions[i].y_offset) * unit,
                  (hb_glyph_info_get_glyph_flags(&infos[i]) & HB_GLYPH_FLAG_UNSAFE_TO_BREAK) != 0};
    if (span.spacing != 0)
        for (unsigned i = 0; i < count; ++i)
            if (i + 1 == count || out[i + 1].cluster != out[i].cluster) out[i].advance += span.spacing;
    hb_buffer_destroy(buffer);
    return out;
}

Paragraph::Cut Paragraph::cut(std::uint32_t from, float width) const {
    const auto count = std::uint32_t(text_.size());
    const auto shown = [&](std::uint32_t to) {
        while (to > from && blank(text_[to - 1])) --to;
        return to;
    };
    if (width <= 0) return {count, count};
    float pen = 0;
    std::uint32_t last = from, inside = from;  // Where a line may end.
    for (auto i = from; i < count; ++i) {
        pen += advances_[i];
        if (pen > width * 1.0001f && !blank(text_[i])) {
            if (last > from) return {last, shown(last)};
            if (anywhere_ && inside > from) return {inside, inside};
        }
        if (breaks_[i] == LINEBREAK_ALLOWBREAK || breaks_[i] == LINEBREAK_MUSTBREAK) last = i + 1;
        if (letter(i + 1)) inside = i + 1;
    }
    return {count, count};
}

Paragraph::Run Paragraph::part(const Run& run, std::uint32_t from, std::uint32_t to) const {
    Run out{std::max(run.from, from), std::min(run.to, to), run.font, run.level, {}};
    if (out.from == run.from && out.to == run.to) return run;
    const auto joins = [&](std::uint32_t at) { return at > run.from && at < run.to && unsafe_[at]; };
    if (joins(out.from) || joins(out.to)) return out.glyphs = shape(out), out;
    const bool backwards = run.level & 1;  // Clusters go down, then.
    const auto first = std::ranges::partition_point(run.glyphs, [&](const Glyph& g) { return backwards ? g.cluster >= out.to : g.cluster < out.from; });
    const auto end = std::partition_point(first, run.glyphs.end(), [&](const Glyph& g) { return backwards ? g.cluster >= out.from : g.cluster < out.to; });
    out.glyphs.assign(first, end);
    return out;
}

std::vector<Paragraph::Run> Paragraph::visual(std::uint32_t from, std::uint32_t to) const {
    std::vector<Run> out;
    if (from >= to) return out;
    const auto add = [&](std::uint32_t first, std::uint32_t end, bool backwards) {
        const auto at = out.size();
        for (auto run = std::ranges::partition_point(runs_, [&](const Run& r) { return r.to <= first; }); run != runs_.end() && run->from < end; ++run) {
            out.push_back(part(*run, first, end));
            out.back().level = backwards;
        }
        if (backwards) std::reverse(out.begin() + std::ptrdiff_t(at), out.end());
    };
    if (!bidi_) return add(from, to, false), out;
    const auto line = SBParagraphCreateLine(bidi_, from, to - from);
    const auto* runs = SBLineGetRunsPtr(line);
    for (std::size_t i = 0; i < SBLineGetRunCount(line); ++i) add(std::uint32_t(runs[i].offset), std::uint32_t(runs[i].offset + runs[i].length), runs[i].level & 1);
    SBLineRelease(line);
    return out;
}
}
