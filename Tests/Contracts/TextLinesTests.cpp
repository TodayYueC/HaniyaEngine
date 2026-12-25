// M4-E: lines of any script. Where long Chinese text breaks, Arabic between Latin letters and emoji, parts that look
// different, letters and carets, glyphs with colours, and input that is wrong: text, numbers and fonts.
#include <haniya/text/Text.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <string>

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace t = haniya::text;

namespace {
template<class T> T value(t::Result<T> result) {
    if (auto* error = std::get_if<t::Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
template<class T> std::string wrong(t::Result<T> result) {
    CHECK(std::holds_alternative<t::Error>(result));
    return std::get<t::Error>(result).message;
}
const std::string fixtures = HANIYA_TEXT_FIXTURES;

struct Fonts {
    std::unique_ptr<t::Library> library = value(t::Library::create(256, 1024));
    t::FontId sans = value(library->loadFile(HANIYA_FONT_SANS)), chinese = value(library->loadFile(HANIYA_FONT_SANS_SC)), arabic = value(library->loadFile(HANIYA_FONT_ARABIC)),
              hand = value(library->loadFile(fixtures + "/noto_handwriting-glyf_colr_1.ttf"));
    Fonts() { CHECK(!library->fallbacks(sans, {chinese, arabic, hand})); }
    t::Details details(const std::string& text, const t::Style& style = {}) const {
        const t::Span one{text};
        return value(library->details(std::span(&one, 1), sans, style));
    }
    t::Layout layout(const std::string& text, const t::Style& style = {}) { return value(library->layout(text, sans, style)); }
};

void append(std::string& out, char32_t c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += char(0xc0 | c >> 6), out += char(0x80 | (c & 63));
    else if (c < 0x10000) out += char(0xe0 | c >> 12), out += char(0x80 | (c >> 6 & 63)), out += char(0x80 | (c & 63));
    else out += char(0xf0 | c >> 18), out += char(0x80 | (c >> 12 & 63)), out += char(0x80 | (c >> 6 & 63)), out += char(0x80 | (c & 63));
}

// What is true of any text: lines and letters follow each other without a gap, and nothing is outside of its line.
void consistent(const t::Details& d, std::uint32_t length) {
    CHECK(!d.lines.empty() && d.lines.front().from == 0 && d.lines.back().to == length);
    for (std::size_t i = 0; i < d.lines.size(); ++i) {
        const auto& l = d.lines[i];
        CHECK(l.from <= l.to && std::isfinite(l.left) && std::isfinite(l.right) && l.left <= l.right && l.top > l.bottom);
        if (i) CHECK(l.from >= d.lines[i - 1].to && l.from <= d.lines[i - 1].to + 2 && l.baseline < d.lines[i - 1].baseline);
    }
    for (std::size_t i = 0; i < d.letters.size(); ++i) {
        const auto& a = d.letters[i];
        CHECK(a.line < d.lines.size() && a.at >= d.lines[a.line].from && a.at < d.lines[a.line].to && a.left <= a.right + 1e-4f);
        if (i) CHECK(a.at > d.letters[i - 1].at && a.line >= d.letters[i - 1].line);
    }
}

void chinese() {
    Fonts f;
    const std::string sentence = "“山高月小，水落石出。”（苏轼《后赤壁赋》）曾日月之几何，而江山不可复识矣！价格是￥1,234.56元——对吗？";
    std::string text;
    std::uint32_t length = 0;
    for (int i = 0; i < 2000; ++i) text += sentence;
    t::Style style;
    style.maxWidth = 20.5f;
    const auto time = [&](const std::string& s) {
        const auto start = std::chrono::steady_clock::now();
        const auto d = f.details(s, style);
        return std::pair{std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(), d};
    };
    const auto [little, part] = time(text.substr(0, sentence.size() * 200));
    const auto [ms, d] = time(text);
    for (const unsigned char c : text) length += (c & 0xc0) != 0x80;
    consistent(d, length);
    CHECK(d.missing == 0 && d.letters.size() == length);
    // Punctuation that ends something begins no line, what opens something ends none, and numbers stay whole.
    std::u32string all;
    for (std::size_t i = 0; i < sentence.size();) {
        const auto c = static_cast<unsigned char>(sentence[i]);
        const int n = c < 0x80 ? 1 : c < 0xe0 ? 2 : 3;
        char32_t v = n == 1 ? c : c & (0xff >> (n + 1));
        for (int k = 1; k < n; ++k) v = v << 6 | (static_cast<unsigned char>(sentence[i + std::size_t(k)]) & 63);
        all += v, i += std::size_t(n);
    }
    const auto at = [&](std::uint32_t i) { return all[i % all.size()]; };
    const std::u32string closing = U"，。”）》！？", opening = U"“（《￥";
    for (const auto& l : d.lines) {
        CHECK(l.right <= 20.51f && (l.to == length || l.right > 15));
        CHECK(!l.from || closing.find(at(l.from)) == closing.npos);
        CHECK(l.to == length || opening.find(at(l.to - 1)) == opening.npos);
        CHECK(l.to == length || !(at(l.to - 1) < 0x80 && at(l.to) < 0x80));
    }
    std::cout << "chinese: " << length << " characters in " << d.lines.size() << " lines, " << ms << " ms; a tenth of it " << little << " ms\n";
    CHECK(ms < little * 30 + 20);  // Not with the square of its length.
}

void directions() {
    Fonts f;
    // In a line that begins with Latin letters the Arabic word stands where it is said, and its letters go to the left.
    const auto d = f.details("ab مرحبا cd");
    consistent(d, 11);
    CHECK(d.missing == 0 && !d.lines[0].backwards && d.letters.size() == 11);
    for (std::size_t i = 3; i < 8; ++i) CHECK(d.letters[i].backwards && d.letters[i].left < (i > 3 ? d.letters[i - 1].left : d.letters[9].left));
    CHECK(d.letters[7].left > d.letters[1].right && d.letters[3].right < d.letters[9].left && !d.letters[9].backwards);
    // Letters are joined: a word is narrower than its letters alone.
    float alone = 0;
    for (const char* one : {"م", "ر", "ح", "ب", "ا"}) alone += f.details(one).right;
    CHECK(d.letters[3].right - d.letters[7].left < alone * .95f);
    // By itself, the paragraph begins at the right; numbers in it are read from the left.
    t::Style start;
    start.align = t::Align::Start;
    const auto own = f.details("سعر 123 (abc)", start);
    CHECK(own.lines[0].backwards && std::abs(own.lines[0].right) < 1e-4f && own.lines[0].left < -3);
    CHECK(own.letters[4].left < own.letters[5].left && own.letters[5].left < own.letters[6].left && own.letters[4].right < own.letters[2].left);
    start.align = t::Align::End;
    CHECK(std::abs(f.details("سعر", start).lines[0].left) < 1e-4f);
    // Or as asked for, by each paragraph alone.
    t::Style forced;
    forced.direction = t::Direction::RightToLeft;
    CHECK(f.details("abc", forced).lines[0].backwards);
    const auto two = f.details("abc\nسعر");
    CHECK(!two.lines[0].backwards && two.lines[1].backwards);
    // Lines break in the order of the text, and a mirrored bracket is another glyph.
    t::Style narrow;
    narrow.maxWidth = 6;
    const auto wrapped = f.details("مرحبا بالعالم ✍🏽 مرحبا abc def بالعالم", narrow);
    std::cout << "directions: " << wrapped.lines.size() << " lines, " << wrapped.missing << " missing\n";
    CHECK(wrapped.lines.size() >= 3 && wrapped.missing == 0);
    for (const auto& l : wrapped.lines) CHECK(l.right - l.left <= 6.01f);
    const auto left = f.layout("(ا"), right = f.layout("ا)");
    CHECK(left.quads.size() == 2 && right.quads.size() == 2);
}

void letters() {
    Fonts f;
    // Several characters, one letter: an accent, a skin tone, one beyond 16 bits.
    const auto d = f.details("e\xcc\x81x\xe2\x9c\x8d\xf0\x9f\x8f\xbdy");
    consistent(d, 7);
    CHECK(d.letters.size() == 4 && d.letters[1].at == 2 && d.letters[2].at == 3 && d.letters[3].at == 6 && d.missing == 0);
    // Letters of a ligature share its width.
    const auto ligature = f.details("ffi");
    CHECK(ligature.letters.size() == 3 && ligature.letters[1].left > .1f && ligature.letters[1].right < ligature.letters[2].right);
    // Spaces behind the end of a line belong to it and have no width; words that are too long go on when asked to.
    t::Style style;
    style.maxWidth = 3;
    const auto spaces = f.details("aaaa   bbbb", style);
    CHECK(spaces.lines.size() == 2 && spaces.lines[0].to == 7 && spaces.letters[5].left == spaces.letters[5].right && spaces.letters[7].left == 0);
    CHECK(f.details("aaaaaaaaaaaaaaaaaaaa", style).lines.size() == 1);
    style.anywhere = true;
    const auto broken = f.details("aaaaaaaaaaaaaaaaaaaa", style);
    CHECK(broken.lines.size() == 4 && broken.right <= 3.01f);
    // A word is divided where it says it may be, and shows that.
    style.anywhere = false;
    const auto plain = f.layout("aaaa\xc2\xad" "aa", {}), divided = f.layout("aaaa\xc2\xad" "aa", style);
    CHECK(plain.quads.size() == 6 && divided.quads.size() == 7 && divided.lines == 2);
    // Line ends of all kinds, and empty lines.
    const auto ends = f.details("a\r\nb\n\nc\xe2\x80\xa8" "d\n");
    CHECK(ends.lines.size() == 6 && ends.lines[1].from == 3 && ends.lines[2].from == 5 && ends.lines[2].to == 5 && ends.lines[5].from == 10);
    CHECK(f.details("a\rb\fc\r").lines.size() == 4);
}

void spans() {
    Fonts f;
    const std::vector<t::Span> parts{{.text = "ab "}, {.text = "BIG", .scale = 3, .color = std::array{1.f, 0.f, 0.f, 1.f}}, {.object = t::Span::Object{2, 1.5f, .5f}}, {.text = "up", .rise = .5f}};
    const auto l = value(f.library->layout(parts, f.sans));
    const auto d = value(f.library->details(parts, f.sans));
    consistent(d, 9);
    CHECK(l.quads.size() == 7 && l.quads[2].span == 1 && l.quads[2].y1 - l.quads[2].y0 > 2 * (l.quads[1].y1 - l.quads[1].y0) && l.quads[6].span == 3 && l.quads[5].y0 > .1f);
    CHECK(d.objects.size() == 1 && d.objects[0].span == 2 && d.objects[0].x1 - d.objects[0].x0 == 2 && d.objects[0].y0 == -.5f && d.objects[0].y1 == 1.5f);
    CHECK(d.letters[6].left == d.objects[0].x0 && d.top > 3 && l.right == d.right);
    // Lines with something large in them are farther apart.
    const auto apart = [&](float scale) {
        const std::vector<t::Span> two{{.text = "a\nb"}, {.text = "c", .scale = scale}, {.text = "\nd"}};
        const auto x = value(f.library->details(two, f.sans));
        return std::pair{x.lines[0].baseline - x.lines[1].baseline, x.lines[1].baseline - x.lines[2].baseline};
    };
    CHECK(std::abs(apart(1).first - 1.25f) < 1e-3f && std::abs(apart(1).second - 1.25f) < 1e-3f && apart(3).first > 2.5f && apart(3).second > 1.6f);
    // Colours alone change no letter: joined ones stay joined, kerning stays.
    const std::vector<t::Span> split{{.text = "مر"}, {.text = "حبا", .color = std::array{1.f, 0.f, 0.f, 1.f}}};
    CHECK(value(f.library->details(split, f.sans)).right == f.details("مرحبا").right);
    // Spacing goes between, and features do what they say.
    const std::vector<t::Span> wide{{.text = "abc", .spacing = .5f}};
    CHECK(std::abs(value(f.library->details(wide, f.sans)).right - f.details("abc").right - 1.5f) < 1e-3f);
    const std::vector<t::Span> unkerned{{.text = "AV", .features = "-kern"}};
    CHECK(value(f.library->details(unkerned, f.sans)).right > f.details("AV").right + .01f);
}

void colours() {
    Fonts f;
    const auto sbix = value(f.library->loadFile(fixtures + "/noto_handwriting-sbix.ttf"));
    CHECK(!f.library->fallbacks(f.chinese, {sbix}));
    const t::Span hand{"✍🏽"};
    std::array<double, 3> mean[2]{};
    float height[2]{};
    for (const auto& [i, font] : {std::pair{0, f.sans}, std::pair{1, f.chinese}}) {
        const auto l = value(f.library->layout(std::span(&hand, 1), font));
        CHECK(l.quads.size() == 1 && l.quads[0].coloured && l.missing == 0);
        const auto& q = l.quads[0];
        const auto page = f.library->atlas(q.page);
        CHECK(page.coloured && page.pixels.size() == std::size_t(page.width) * page.width * 4);
        double seen = 0;
        for (std::uint32_t y = q.ay; y < std::uint32_t(q.ay + q.ah); ++y)
            for (std::uint32_t x = q.ax; x < std::uint32_t(q.ax + q.aw); ++x) {
                const auto* p = &page.pixels[(std::size_t{y} * page.width + x) * 4];
                for (std::size_t c = 0; c < 3; ++c) mean[i][c] += double(p[c]) * p[3];
                seen += p[3];
                CHECK(p[3] || p[0] + p[1] + p[2] > 0);  // No black for a filter to mix in.
            }
        for (auto& c : mean[i]) c /= seen;
        CHECK(seen / 255 > .2 * q.aw * q.ah);
        height[i] = q.y1 - q.y0;
        // The same as a picture of the size that is asked for.
        const auto o = value(f.library->outline(std::span(&hand, 1), font, {}, 40));
        CHECK(o.parts.empty() && o.pictures.size() == 1 && std::abs(double(o.pictures[0].height) / 40 - height[i]) < .06);
    }
    std::cout << "colours: painted " << mean[0][0] << " " << mean[0][1] << " " << mean[0][2] << ", stored " << mean[1][0] << " " << mean[1][1] << " " << mean[1][2] << "; " << height[0] << " and " << height[1] << " em high\n";
    // A brown hand by either way, right side up at the same size.
    CHECK(mean[0][0] > mean[0][2] + 8 && std::abs(height[0] - height[1]) < .15f);
    for (std::size_t c = 0; c < 3; ++c) CHECK(std::abs(mean[0][c] - mean[1][c]) < 12);
    // Letters and pictures are on pages of their own; as text, the hand has no colours in a font without them.
    const auto mixed = f.layout("a✍");
    CHECK(mixed.quads.size() == 2 && mixed.quads[0].page != mixed.quads[1].page && !mixed.quads[0].coloured);
}

void malformed() {
    Fonts f;
    CHECK(wrong(f.library->layout("ok \xe4\xb8", f.sans)).find("byte 3") != std::string::npos);
    CHECK(wrong(f.library->layout("\xed\xa0\x80", f.sans)).find("byte 0") != std::string::npos);  // Half of a pair.
    const auto refuse = [&](t::Span span) {
        const std::vector<t::Span> parts{{.text = "a"}, std::move(span)};
        const auto why = wrong(f.library->details(parts, f.sans));
        CHECK(why.find("span 1") != std::string::npos);
        return why;
    };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    refuse({.text = "x", .font = 99});
    refuse({.text = "x", .scale = 0});
    refuse({.text = "x", .rise = nan});
    refuse({.text = "x", .edge = t::Span::Edge{1}});
    refuse({.text = "x", .shadow = t::Span::Shadow{0, 0, -1}});
    refuse({.object = t::Span::Object{-1, 0, 0}});
    CHECK(refuse({.text = "x", .features = "kern,what is this"}).find("what is this") != std::string::npos);
    CHECK(value(f.library->details({}, f.sans)).lines.size() == 1);

    // Anything that is Unicode, in any order: marks without letters, controls, half of what belongs together.
    std::mt19937 random(7);
    const char32_t pool[]{'a', ' ', '\n', '\r', '\t', 0x301, 0x200d, 0xfe0f, 0xfe0e, 0x270d, 0x1f3fd, 0x1f1e8, 0x1f1f3, 0x20e3, 0x202e, 0x202c, 0x2066, 0x2067, 0x2069, 0x200f, 0x645, 0x627, 0x64b, 0x640,
                          0x4e16, 0x3002, 0xad, 0x2028, 0x5d0, '(', ')', '1', 0xfffc, 0, 0x7f, 0x10ffff, 0xe0067, 0x0e33, 0x0915, 0x094d, 0x1100, 0x1161, 0xfeff};
    for (int round = 0; round < 3000; ++round) {
        std::vector<t::Span> parts(1 + random() % 3);
        std::uint32_t length = 0;
        for (auto& part : parts) {
            if (random() % 8 == 0) { part.object = t::Span::Object{1, 1, 0}, ++length; continue; }
            for (auto n = random() % 30; n--;) {
                const auto c = random() % 5 ? pool[random() % std::size(pool)] : char32_t(random() % 0xd800);
                append(part.text, c), length += c > 0xffff ? 2 : 1;
            }
            part.scale = random() % 2 ? 1.f : 2.f;
        }
        t::Style style;
        style.maxWidth = random() % 3 ? float(random() % 100) / 10 : 0;
        style.anywhere = random() % 2, style.direction = t::Direction(random() % 3), style.align = t::Align(random() % 5);
        const auto d = value(f.library->details(parts, f.sans, style));
        consistent(d, length);
        const auto l = value(f.library->layout(parts, f.sans, style));
        CHECK(l.right == d.right && l.missing == d.missing && l.objects.size() == d.objects.size());
    }

    // Brackets of directions inside of each other, far deeper than Unicode follows them.
    std::string deep;
    for (int i = 0; i < 20000; ++i) append(deep, 0x2067), deep += 'a';
    consistent(f.details(deep), 40000);

    // Damaged fonts are refused, or draw what they still can.
    std::size_t refused = 0, drawn = 0;
    for (const char* name : {"/noto_handwriting-glyf_colr_1.ttf", "/noto_handwriting-sbix.ttf"}) {
        std::ifstream in(fixtures + name, std::ios::binary);
        const std::vector<std::uint8_t> good{std::istreambuf_iterator<char>(in), {}};
        for (int round = 0; round < 400; ++round) {
            auto bad = good;
            for (int n = 0; n < 12; ++n) bad[random() % bad.size()] = std::uint8_t(random());
            if (round % 4 == 0) bad.resize(random() % bad.size());
            auto library = value(t::Library::create(256, 512));
            const auto font = library->load(std::move(bad), "damaged");
            if (std::holds_alternative<t::Error>(font)) { ++refused; continue; }
            const auto l = library->layout("✍🏽 ✍", std::get<t::FontId>(font));
            drawn += std::holds_alternative<t::Layout>(l);
        }
    }
    std::cout << "damaged fonts: " << refused << " refused, " << drawn << " drawn\n";
    CHECK(refused > 20 && drawn > 100);
}
}

int main() try {
    chinese();
    directions();
    letters();
    spans();
    colours();
    malformed();
    std::cout << "lines passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << "\n";
    return 1;
}
