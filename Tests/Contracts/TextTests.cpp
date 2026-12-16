// D-005: haniya_text on the default fonts. Mixed Latin and Chinese text takes glyphs from the
// primary font and its fallback; kerning and combining marks come from shaping; lines wrap at spaces
// and between ideographs; alignment, bounds, the atlas and its dirty rectangle behave; bad input
// fails readably.
#include <haniya/text/Text.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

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
    // A small atlas fills up and says so.
    auto small = value(t::Library::create(64));
    const auto font = value(small->loadFile(HANIYA_FONT_SANS_SC));
    CHECK(codeOf(small->layout("一二三四五六七八九十", font)) == t::ErrorCode::Exhausted);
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
}

int main() try {
    mixedScripts();
    shaping();
    wrappingAndAlignment();
    atlas();
    failures();
    std::cout << "text passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << "\n";
    return 1;
}
