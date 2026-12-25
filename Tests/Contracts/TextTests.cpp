// D-005: haniya_text on the default fonts. Mixed Latin and Chinese text takes glyphs from the
// primary font and its fallback; kerning and combining marks come from shaping; lines wrap at spaces
// and between ideographs; alignment, bounds, the atlas and its dirty rectangle behave; bad input
// fails readably.
#include <haniya/text/Text.hpp>
#include <Distance.hpp>
#include <freetype/ftmodapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <tuple>

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace t = haniya::text;

namespace {
template<class T> T value(t::Result<T> result) {
    if (auto* error = std::get_if<t::Error>(&result))
        throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
template<class T> t::ErrorCode codeOf(t::Result<T> result) {
    CHECK(std::holds_alternative<t::Error>(result));
    return std::get<t::Error>(result).code;
}

struct Fonts {
    std::unique_ptr<t::Library> library = value(t::Library::create());
    t::FontId sans = value(library->loadFile(HANIYA_FONT_SANS));
    t::FontId chinese = value(library->loadFile(HANIYA_FONT_SANS_SC));
    Fonts() {
        if (auto error = library->fallbacks(sans, {chinese}))
            throw std::runtime_error(error->message);
    }
};

void mixedScripts() {
    Fonts f;
    const auto layout = value(f.library->layout("Hello 世界", f.sans));
    CHECK(layout.quads.size() == 7 && layout.missing == 0 && layout.lines == 1);  // the space draws nothing
    for (int i = 0; i < 5; ++i)
        CHECK(layout.quads[i].font == f.sans);
    CHECK(layout.quads[5].font == f.chinese && layout.quads[6].font == f.chinese);
    // Left to right, on the baseline, inside the line box.
    for (std::size_t i = 1; i < layout.quads.size(); ++i)
        CHECK(layout.quads[i].x0 > layout.quads[i - 1].x0);
    CHECK(layout.left == 0 && layout.right > 3 && layout.top > .7f && layout.bottom < -.1f);
    // Without the fallback the Chinese characters are missing and drawn as .notdef.
    auto alone = value(t::Library::create());
    const auto sans = value(alone->loadFile(HANIYA_FONT_SANS));
    CHECK(value(alone->layout("世界", sans)).missing == 2);
    std::cout << "mixed scripts: " << f.library->glyphs() << " glyphs, " << layout.right << " em wide\n";
}

void shaping() {
    Fonts f;
    // Kerning pulls V under A.
    const auto pair = value(f.library->layout("AV", f.sans));
    const auto a = value(f.library->layout("A", f.sans)), v = value(f.library->layout("V", f.sans));
    CHECK(pair.right < a.right + v.right - .01f);
    // e + combining acute composes to the font's é; q has no precomposed form, so its accent is a
    // separate mark placed over the letter instead of after it.
    CHECK(value(f.library->layout("e\xcc\x81", f.sans)).quads.size() == 1);
    const auto accented = value(f.library->layout("q\xcc\x81", f.sans));
    CHECK(accented.quads.size() == 2);
    const auto& base = accented.quads[0];
    const auto& mark = accented.quads[1];
    CHECK(mark.x0 < base.x1 && mark.x1 > base.x0 && mark.y0 > base.y0);
    // Same input, same output; glyphs are rendered once.
    const auto glyphs = f.library->glyphs();
    const auto again = value(f.library->layout("AV", f.sans));
    CHECK(f.library->glyphs() == glyphs && again.quads.size() == pair.quads.size() && again.right == pair.right);
}

void wrappingAndAlignment() {
    Fonts f;
    t::Style style;
    style.size = 2;
    style.maxWidth = 12;  // 6 em
    const auto words = value(f.library->layout("the quick brown fox jumps", f.sans, style));
    CHECK(words.lines >= 2 && words.right <= 12.01f);
    const auto ideographs = value(f.library->layout("这是一段需要自动换行的中文文本", f.sans, style));
    CHECK(ideographs.lines >= 2 && ideographs.right <= 12.01f && ideographs.quads.size() == 15);
    // Explicit newlines start lines; lines go down by lineHeight * size.
    const auto two = value(f.library->layout("a\nb", f.sans, style));
    CHECK(two.lines == 2 && std::abs((two.quads[0].y0 - two.quads[1].y0) - 2.5f) < .01f);
    // Centred text is symmetric about x = 0; right-aligned text ends there.
    style.maxWidth = 0;
    style.align = t::Align::Center;
    const auto centred = value(f.library->layout("centred", f.sans, style));
    CHECK(std::abs(centred.left + centred.right) < .01f);
    style.align = t::Align::Right;
    const auto right = value(f.library->layout("right", f.sans, style));
    CHECK(std::abs(right.right) < .01f && right.left < 0);
    // The baseline chooses what is at y = 0; the lines keep their distances.
    const auto standing = value(f.library->layout("a\nb", f.sans, style));
    const float tall = standing.top - standing.bottom;
    for (const auto& [baseline, top] : {std::pair{t::Baseline::Top, 0.f}, std::pair{t::Baseline::Middle, tall / 2}, std::pair{t::Baseline::Bottom, tall}}) {
        style.baseline = baseline;
        const auto moved = value(f.library->layout("a\nb", f.sans, style));
        CHECK(std::abs(moved.top - top) < .01f && std::abs(moved.top - moved.bottom - tall) < .01f);
        CHECK(std::abs((moved.quads[1].y0 - standing.quads[1].y0) - (top - standing.top)) < .01f);
    }
    style.baseline = t::Baseline::Alphabetic;
    const auto empty = value(f.library->layout("", f.sans, style));
    CHECK(empty.quads.empty() && empty.lines == 1);
}

void atlas() {
    Fonts f;
    auto view = f.library->atlas();
    CHECK(view.width == 2048 && view.x1 <= view.x0);
    value(f.library->layout("SDF", f.sans));
    view = f.library->atlas();
    CHECK(view.x1 > view.x0 && view.y1 > view.y0 && view.version == 3);
    // Distance field: 128 on the outline, above it inside the strokes, falling to 0 at the spread.
    int brightest = 0, darkest = 255;
    for (std::uint32_t y = view.y0; y < view.y1; ++y)
        for (std::uint32_t x = view.x0; x < view.x1; ++x) {
            brightest = std::max<int>(brightest, view.pixels[std::size_t{y} * view.width + x]);
            darkest = std::min<int>(darkest, view.pixels[std::size_t{y} * view.width + x]);
        }
    std::cout << "atlas: distances " << darkest << " to " << brightest << "\n";
    CHECK(brightest > 150 && darkest < 20);
    f.library->clean();
    view = f.library->atlas();
    CHECK(view.x1 <= view.x0);
    value(f.library->layout("SDF", f.sans));
    CHECK(f.library->atlas().x1 <= f.library->atlas().x0);  // nothing new
    auto replay = std::vector<std::uint8_t>(view.pixels.begin(), view.pixels.end());
    value(f.library->layout("SDF世", f.sans));
    const auto next = f.library->atlas();
    CHECK(next.version == view.version + 1 && next.x0 > 0 && next.x1 < next.width);
    for (auto y = next.y0; y < next.y1; ++y) {
        const auto start = std::size_t{y} * next.width + next.x0;
        for (auto i = start; i < start + next.x1 - next.x0; ++i) {
            CHECK(replay[i] == 0);
            replay[i] = next.pixels[i];
        }
    }
    CHECK(std::equal(replay.begin(), replay.end(), next.pixels.begin()));
    // Only a glyph that is larger than a page has no place.
    auto small = value(t::Library::create(64));
    const auto font = value(small->loadFile(HANIYA_FONT_SANS_SC));
    const auto many = value(small->layout("一二三四五六七八九十", font));
    CHECK(many.quads.size() == 10 && small->pages() > 1);
    const auto full = small->layout("⸻", font);  // The dash of three letters' width.
    CHECK(codeOf(full) == t::ErrorCode::Exhausted);
    // It also says what to do about it.
    CHECK(std::get<t::Error>(full).message.find("CanvasTexture") != std::string::npos);
}

void failures() {
    Fonts f;
    CHECK(codeOf(f.library->load({1, 2, 3, 4}, "junk")) == t::ErrorCode::Corrupt);
    CHECK(codeOf(f.library->loadFile("no-such-font.ttf")) == t::ErrorCode::MissingInput);
    CHECK(codeOf(f.library->layout("x", 99)) == t::ErrorCode::InvalidValue);
    CHECK(codeOf(f.library->layout("\xff\xfe", f.sans)) == t::ErrorCode::InvalidValue);
    t::Style bad;
    bad.size = 0;
    CHECK(codeOf(f.library->layout("x", f.sans, bad)) == t::ErrorCode::InvalidValue);
    bad.size = 1;
    bad.maxWidth = std::numeric_limits<float>::infinity();
    CHECK(codeOf(f.library->layout("x", f.sans, bad)) == t::ErrorCode::InvalidValue);
    CHECK(f.library->fallbacks(f.sans, {f.sans}).has_value());
    CHECK(codeOf(t::Library::create(16)) == t::ErrorCode::OutOfRange);
}

// Games used to stop at a 1,024 pixel atlas; 400 different characters need more.
void growth() {
    Fonts f;
    f.library = value(t::Library::create(256, 8192));
    f.sans = value(f.library->loadFile(HANIYA_FONT_SANS_SC));
    const auto utf8 = [](std::uint32_t c) {
        return std::string{char(0xe0 | (c >> 12)), char(0x80 | ((c >> 6) & 63)), char(0x80 | (c & 63))};
    };
    const auto early = value(f.library->layout(utf8(0x4e00), f.sans));
    const auto width = f.library->atlas().width;
    const auto patch = [&](const t::Layout& l) {
        const auto view = f.library->atlas();
        const auto& q = l.quads[0];
        std::vector<std::uint8_t> out;
        for (int y = 0; y < int(q.ah); ++y)
            for (int x = 0; x < int(q.aw); ++x)
                out.push_back(view.pixels[std::size_t(int(q.ay) + y) * view.width + std::size_t(int(q.ax) + x)]);
        return out;
    };
    const auto before = patch(early);
    std::string text;
    for (std::uint32_t c = 0x4e00; c < 0x4e00 + 400; ++c) text += utf8(c);
    const auto layout = value(f.library->layout(text, f.sans));
    const auto view = f.library->atlas();
    CHECK(width == 256 && view.width > 1024 && view.width == view.height && view.pixels.size() == std::size_t(view.width) * view.height);
    std::cout << "atlas grew to " << view.width << " for " << f.library->glyphs() << " glyphs, " << layout.missing << " missing\n";
    CHECK(layout.quads.size() == 400 && f.library->glyphs() + layout.missing >= 400);
    CHECK(patch(early) == before && view.x0 == 0 && view.x1 == view.width);  // Kept in place, and all of it is new to a device.
    // Without room to grow there are more pages, and none of the glyphs gets lost.
    auto small = value(t::Library::create(256, 256));
    const auto font = value(small->loadFile(HANIYA_FONT_SANS_SC));
    const auto paged = value(small->layout(text, font));
    CHECK(paged.quads.size() == layout.quads.size() && small->pages() > 10 && paged.quads.back().page == small->pages() - 1);
    for (std::size_t i = 0; i < paged.quads.size(); ++i) {
        const auto &a = paged.quads[i], &b = layout.quads[i];
        const auto page = small->atlas(a.page);
        CHECK(a.x0 == b.x0 && a.aw == b.aw && a.ax + a.aw <= 256 && a.ay + a.ah <= 256);
        for (std::size_t y = 0; y < a.ah; ++y)
            CHECK(std::equal(&page.pixels[(a.ay + y) * 256 + a.ax], &page.pixels[(a.ay + y) * 256 + a.ax] + a.aw, &view.pixels[(b.ay + y) * view.width + b.ax]));
    }
}

void outlines() {
    Fonts f;
    t::Style style;
    style.size = 100;
    style.align = t::Align::Center;
    const auto text = std::string("Ag \xe4\xb8\x96\nx");
    const t::Span one{text};
    const auto shape = value(f.library->outline(std::span(&one, 1), f.sans, style));
    CHECK(shape.parts.size() == 1 && shape.pictures.empty());
    const auto& commands = shape.parts[0].commands;
    const auto layout = value(f.library->layout(text, f.sans, style));
    // Same metrics as the drawn text, and the curves stay within them.
    CHECK(shape.lines == 2 && shape.missing == 0 && shape.left == layout.left && shape.right == layout.right && shape.top == layout.top);
    const std::size_t counts[] = {2, 2, 4, 6, 0};
    std::size_t moves = 0, closes = 0;
    double low = 1e9, high = -1e9;
    for (std::size_t i = 0; i < commands.size();) {
        const int op = int(commands[i++]);
        CHECK(op >= 0 && op <= 4);
        moves += op == 0;
        closes += op == 4;
        for (std::size_t k = 1; k < counts[op]; k += 2) {
            low = std::min(low, commands[i + k]);
            high = std::max(high, commands[i + k]);
        }
        i += counts[op];
    }
    CHECK(moves == closes && moves >= 6 && high < shape.top + 1 && high > 70 && low < -100);
    // The atlas is left alone: outlines have no size to run out of.
    auto fresh = value(t::Library::create());
    const auto font = value(fresh->loadFile(HANIYA_FONT_SANS));
    CHECK(!value(fresh->outline(std::span(&one, 1), font, style)).parts.empty() && fresh->glyphs() == 0);
}
}

// The same distances as FreeType's own renderer for the letters of both fonts, in a fraction of the time.
void distances() {
    FT_Library library{};
    CHECK(FT_Init_FreeType(&library) == 0);
    FT_UInt spread = 8;
    FT_Property_Set(library, "sdf", "spread", &spread);
    for (const auto& [file, first, step] : {std::tuple{HANIYA_FONT_SANS, 0x21, 1}, std::tuple{HANIYA_FONT_SANS_SC, 0x4e00, 97}}) {
        FT_Face face{};
        CHECK(FT_New_Face(library, file, 0, &face) == 0 && FT_Set_Pixel_Sizes(face, 0, 48) == 0);
        double ours = 0, theirs = 0;
        std::size_t pixels = 0, unlike = 0, broken = 0, brokenTheirs = 0;
        int most = 0, glyphs = 0;
        for (int i = 0; i < 200; ++i) {
            const auto glyph = FT_Get_Char_Index(face, FT_ULong(first + i * step));
            if (!glyph || FT_Load_Glyph(face, glyph, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0 || !face->glyph->outline.n_points) continue;
            const auto start = std::chrono::steady_clock::now();
            const auto field = t::distanceField(face->glyph->outline, spread);
            const auto middle = std::chrono::steady_clock::now();
            CHECK(FT_Render_Glyph(face->glyph, FT_RENDER_MODE_SDF) == 0);
            theirs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - middle).count();
            ours += std::chrono::duration<double, std::milli>(middle - start).count();
            const auto& bitmap = face->glyph->bitmap;
            CHECK(field.width == bitmap.width && field.height == bitmap.rows && field.left == face->glyph->bitmap_left && field.top == face->glyph->bitmap_top);
            for (std::size_t p = 0; p < field.pixels.size(); ++p) {
                const int off = std::abs(int(field.pixels[p]) - int(bitmap.buffer[p]));
                most = std::max(most, off), unlike += off > 2, ++pixels;
            }
            // From one pixel to the next a distance changes by a pixel at most: what does not is wrong.
            for (std::size_t p = 1; p < field.pixels.size(); ++p)
                if (p % field.width) {
                    broken += std::abs(int(field.pixels[p]) - int(field.pixels[p - 1])) > 128 / int(spread) + 1;
                    brokenTheirs += std::abs(int(bitmap.buffer[p]) - int(bitmap.buffer[p - 1])) > 128 / int(spread) + 1;
                }
            ++glyphs;
        }
        std::cout << "distances: " << glyphs << " glyphs, " << ours / glyphs << " ms each, FreeType " << theirs / glyphs << " ms; " << unlike << " of " << pixels << " pixels differ by more than 2, at most " << most << "; wrong steps " << broken << " and " << brokenTheirs << "\n";
        CHECK(glyphs > 100 && unlike * 1000 < pixels && broken == 0);
        FT_Done_Face(face);
    }
    FT_Done_FreeType(library);
}

int main() try {
    distances();

    mixedScripts();
    shaping();
    wrappingAndAlignment();
    atlas();
    failures();
    growth();
    outlines();
    std::cout << "text passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << "\n";
    return 1;
}
