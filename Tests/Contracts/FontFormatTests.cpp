// WOFF, WOFF2 and BMFont: every one becomes a font with outlines. FontFormatTests <fixtures>
#include "FormatSupport.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>

namespace {
using namespace formattest;

// Reads the parts of a TrueType font that the engine writes.
struct Font {
    const std::vector<std::uint8_t>& b;
    std::uint32_t number(std::size_t at, int size) const {
        std::uint32_t v = 0;
        for (int i = 0; i < size; ++i) v = v << 8 | b.at(at + std::size_t(i));
        return v;
    }
    int whole(std::size_t at) const { return std::int16_t(number(at, 2)); }
    std::size_t table(std::string_view tag) const {
        for (std::uint32_t i = 0; i < number(4, 2); ++i)
            if (std::memcmp(&b[12 + i * 16], tag.data(), 4) == 0) return number(12 + i * 16 + 8, 4);
        return 0;
    }
    std::string bytes(std::string_view tag) const {
        for (std::uint32_t i = 0; i < number(4, 2); ++i)
            if (std::memcmp(&b[12 + i * 16], tag.data(), 4) == 0) return {b.begin() + std::ptrdiff_t(table(tag)), b.begin() + std::ptrdiff_t(table(tag) + number(12 + i * 16 + 12, 4))};
        return {};
    }
    std::uint32_t glyph(std::uint32_t character) const {
        const auto map = table("cmap") + number(table("cmap") + 8, 4);
        for (std::uint32_t i = 0; i < number(map + 12, 4); ++i) {
            const auto group = map + 16 + i * 12;
            if (character >= number(group, 4) && character <= number(group + 4, 4)) return number(group + 8, 4) + character - number(group, 4);
        }
        return 0;
    }
    int advance(std::uint32_t character) const { return int(number(table("hmtx") + glyph(character) * 4, 2)); }
    std::vector<std::vector<std::array<int, 2>>> contours(std::uint32_t character) const {
        const auto loca = table("loca") + glyph(character) * 4, at = table("glyf") + number(loca, 4);
        if (number(loca, 4) == number(loca + 4, 4)) return {};
        std::vector<std::vector<std::array<int, 2>>> out;
        std::size_t points = 0;
        const auto count = number(at, 2);
        for (std::uint32_t c = 0; c < count; ++c) {
            const auto end = number(at + 10 + c * 2, 2) + 1;
            out.emplace_back(end - points);
            points = end;
        }
        auto from = at + 10 + count * 2 + 2 + points;
        for (std::size_t axis = 0; axis < 2; ++axis) {
            int v = 0;
            for (auto& contour : out) for (auto& p : contour) p[axis] = v += whole(from), from += 2;
        }
        return out;
    }
    // Positive for what is filled, less the holes.
    double area(std::uint32_t character) const {
        double sum = 0;
        for (const auto& c : contours(character))
            for (std::size_t i = 0; i < c.size(); ++i) {
                const auto &p = c[i], &q = c[(i + 1) % c.size()];
                sum += double(q[0] - p[0]) * (q[1] + p[1]) / 2;
            }
        return sum;
    }
};
const content::FontAsset& good(const Loaded& loaded) {
    check(bool(loaded.value), loaded.error.path + ": " + loaded.error.message);
    return std::get<content::FontAsset>(*loaded.value);
}

// A picture as an uncompressed TGA, white where the drawing has a mark; '+' is half there.
std::string tga(const std::vector<std::string>& rows) {
    const auto w = rows[0].size(), h = rows.size();
    std::string out{0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, char(w), char(w >> 8), char(h), char(h >> 8), 32, 0x28};
    for (const auto& row : rows) for (const char c : row) out += std::string(3, '\xFF') + (c == '#' ? '\xFF' : c == '+' ? '\x80' : '\0');
    return out;
}
const std::vector<std::string> drawing{
    "####.....#..++++",
    "#..#....#...++++",
    "#..#...#....++++",
    "####........++++"};
std::string text(const std::string& more = "") {
    return "info face=\"Tiny & x\" size=-8 bold=0 charset=\"\" unicode=1 padding=0,0,0,0\r\ncommon lineHeight=10 base=8 scaleW=16 scaleH=4 pages=1 packed=0 alphaChnl=0 redChnl=4\r\n"
           "page id=0 file=\"tiny.tga\"\r\nchars count=4\r\n"
           "char id=32 x=0 y=0 width=0 height=0 xoffset=0 yoffset=0 xadvance=3 page=0 chnl=15\r\n"
           "char id=65   x=0  y=0  width=4  height=4 xoffset=1 yoffset=4 xadvance=6 page=0 chnl=15 letter=\"A\"\r\n"
           "char id=34 x=7 y=0 width=3 height=3 xoffset=0 yoffset=-1 xadvance=4 page=0 chnl=0 letter=\"\"\"\r\n"
           "char id=128512 x=4 y=0 width=3 height=1 xoffset=0 yoffset=0 xadvance=4 page=0 chnl=15\r\n"
           "kernings count=1\r\nkerning first=65 second=34 amount=-2\r\n" + more;
}
std::string xml() {
    return "<?xml version=\"1.0\"?>\n<!-- a > b -->\n<font>\n <info face=\"Tiny &amp; x\" size=\"8\" unicode=\"1\"/>\n <common lineHeight=\"10\" base=\"8\" pages=\"1\" alphaChnl=\"0\" redChnl=\"4\"/>\n"
           " <pages><page id=\"0\" file=\"tiny.tga\"/></pages>\n <chars count=\"4\">\n  <char id=\"32\" x=\"0\" y=\"0\" width=\"0\" height=\"0\" xoffset=\"0\" yoffset=\"0\" xadvance=\"3\" page=\"0\" chnl=\"15\"/>\n"
           "  <char id=\"65\" x=\"0\" y=\"0\" width=\"4\" height=\"4\" xoffset=\"1\" yoffset=\"4\" xadvance=\"6\" page=\"0\" chnl=\"15\"/>\n"
           "  <char id=\"34\" x=\"7\" y=\"0\" width=\"3\" height=\"3\" xoffset=\"0\" yoffset=\"-1\" xadvance=\"4\" page=\"0\" chnl=\"0\" letter='\"'/>\n"
           "  <char id=\"128512\" x=\"4\" y=\"0\" width=\"3\" height=\"1\" xoffset=\"0\" yoffset=\"0\" xadvance=\"4\" page=\"0\" chnl=\"15\"/>\n"
           " </chars>\n <kernings count=\"1\"><kerning first=\"65\" second=\"34\" amount=\"-2\"/></kernings>\n</font>\n";
}
std::string binary() {
    std::string out = "BMF\3";
    const auto n = [](std::string& to, std::int64_t v, int size) { for (int i = 0; i < size; ++i) to += char(v >> (i * 8)); };
    const auto block = [&](int kind, const std::string& body) { out += char(kind), n(out, std::int64_t(body.size()), 4), out += body; };
    std::string info, common, chars, kern;
    n(info, -8, 2), n(info, 0x40, 1), info += std::string(11, '\0') + "Tiny & x" + '\0';
    n(common, 10, 2), n(common, 8, 2), n(common, 16, 2), n(common, 4, 2), n(common, 1, 2), n(common, 0, 1), n(common, 0, 1), n(common, 4, 1), n(common, 4, 1), n(common, 4, 1);
    for (const auto& c : std::vector<std::array<int, 10>>{{32, 0, 0, 0, 0, 0, 0, 3, 0, 15}, {65, 0, 0, 4, 4, 1, 4, 6, 0, 15}, {34, 7, 0, 3, 3, 0, -1, 4, 0, 0}, {128512, 4, 0, 3, 1, 0, 0, 4, 0, 15}}) {
        n(chars, c[0], 4);
        for (int i = 1; i < 8; ++i) n(chars, c[std::size_t(i)], 2);
        n(chars, c[8], 1), n(chars, c[9], 1);
    }
    n(kern, 65, 4), n(kern, 34, 4), n(kern, -2, 2);
    block(1, info), block(2, common), block(3, std::string("tiny.tga") + '\0'), block(4, chars), block(5, kern);
    return out;
}

void run(const std::filesystem::path& folder) {
    std::map<std::string, std::string> files;
    for (const char* name : {"noto-few.ttf", "noto-few.woff", "noto-few.woff2", "DejaVu-sdf.fnt", "DejaVu-sdf.png"}) files[name] = slurp(folder / name);
    const auto open = [&](const std::string& name, const Options& options = {}) { return load(files, name, options, "asset.font"); };

    // Compressed fonts hold the same tables. WOFF2 writes glyphs anew, which says the same in other bytes.
    const auto plain = good(open("noto-few.ttf"));
    for (const std::string kind : {"woff", "woff2"}) {
        const auto font = good(open("noto-few." + kind));
        check(font.sourceFormat == kind && font.family == plain.family && !font.family.empty(), kind + " has the family of the font");
        for (const char* tag : {"cmap", "hmtx", "GSUB", "GPOS", "name"}) check(!Font{plain.bytes}.bytes(tag).empty() && Font{font.bytes}.bytes(tag) == Font{plain.bytes}.bytes(tag), kind + ": table " + tag);
        bad(open("noto-few." + kind, {{"face", "1"}}), ErrorCode::OutOfRange, "has 1 font", kind + " with a second font");
        const auto whole = files["noto-few." + kind];
        for (const double part : {.01, .3, .7, .99}) {
            files["cut." + kind] = whole.substr(0, std::size_t(double(whole.size()) * part));
            const auto cut = open("cut." + kind);
            check(!cut.value && cut.error.path.find("cut." + kind) != std::string::npos, kind + " cut short should not load");
        }
        for (std::size_t i = 48; i < whole.size(); i += 97) {  // Damaged fonts are errors or fonts, never the end of the program.
            auto broken = whole;
            broken[i] = char(broken[i] ^ 0x41);
            files["cut." + kind] = broken;
            (void)open("cut." + kind);
        }
        files["wrong.ttf"] = whole;
        bad(open("wrong.ttf"), ErrorCode::InvalidValue, "rename the file to ." + kind, kind + " that is called TTF");
    }

    // A font of pixels, written in the three forms: the same font each time, with exact edges.
    files["tiny.tga"] = tga(drawing);
    files["text.fnt"] = text(), files["xml.fnt"] = xml(), files["binary.fnt"] = binary();
    const auto tiny = good(open("text.fnt"));
    for (const char* other : {"xml.fnt", "binary.fnt"}) check(good(open(other)).bytes == tiny.bytes, std::string(other) + " is another font than text.fnt");
    const Font f{tiny.bytes};
    const int unit = f.whole(f.table("head") + 18) / 8;
    check(tiny.sourceFormat == "bmfont" && tiny.family == "Tiny & x" && unit == 128, "size and name");
    check(f.whole(f.table("hhea") + 4) == 8 * unit && f.whole(f.table("hhea") + 6) == -2 * unit, "the base line and the height of lines");
    check(f.advance(65) == 6 * unit && f.advance(32) == 3 * unit && f.glyph(66) == 0 && f.contours(32).empty(), "steps from character to character");
    const auto ring = f.contours(65);
    check(ring.size() == 2 && ring[0].size() == 4 && ring[1].size() == 4 && ring[0][0] == std::array{unit, 4 * unit} && f.area(65) == 12. * unit * unit, "a ring of texels");
    check(f.contours(34).size() == 3 && f.area(34) == 3. * unit * unit, "texels that meet at a corner stay apart");
    check(f.glyph(128512) && f.contours(128512).empty(), "an empty picture is an empty glyph");
    const auto kern = f.table("kern");
    check(kern && f.number(kern + 18, 2) == f.glyph(65) && f.number(kern + 20, 2) == f.glyph(34) && f.whole(kern + 22) == -2 * unit, "kerning");

    // Smooth edges: a disc keeps its size, wherever the values cross one half.
    std::vector<std::string> disc(32, std::string(32, '.'));
    std::string smooth = tga(disc);
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) smooth[std::size_t(18 + (y * 32 + x) * 4 + 3)] = char(std::lround(std::clamp(10.5 - std::hypot(x - 15.5, y - 15.5), 0., 1.) * 255));
    files["disc.tga"] = smooth;
    files["disc.fnt"] = "info face=Disc size=32\ncommon lineHeight=32 base=32\npage id=0 file=disc.tga\nchar id=79 x=0 y=0 width=32 height=32 xoffset=0 yoffset=0 xadvance=32";
    const auto disk = good(open("disc.fnt"));
    const double scale = Font{disk.bytes}.whole(Font{disk.bytes}.table("head") + 18) / 32.;
    check(std::abs(Font{disk.bytes}.area(79) / scale / scale - 3.14159265 * 100) < 3, "a disc");
    // With a hole in the middle and in one channel of four.
    auto packed = tga(disc);
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
        const double r = std::hypot(x - 15.5, y - 15.5);
        packed[std::size_t(18 + (y * 32 + x) * 4 + 1)] = char(std::lround(std::clamp(std::min(10.5 - r, r - 4.5), 0., 1.) * 255));
        packed[std::size_t(18 + (y * 32 + x) * 4 + 3)] = '\xFF';
    }
    files["disc.tga"] = packed;
    files["disc.fnt"] += " chnl=2";
    const auto rings = good(open("disc.fnt"));
    check(Font{rings.bytes}.contours(79).size() == 2 && std::abs(Font{rings.bytes}.area(79) / scale / scale - 3.14159265 * 75) < 3, "a ring in the green channel");

    // A font that a tool made, with distances for values.
    const auto far = good(open("DejaVu-sdf.fnt"));
    check(far.family == "DejaVu Sans Mono" && Font{far.bytes}.contours('o').size() == 2 && Font{far.bytes}.contours('8').size() == 3 && Font{far.bytes}.contours('i').size() == 2, "letters have their holes and dots");

    // What is wrong is said where it is.
    const auto broken = [&](const std::string& from, const std::string& to, ErrorCode code, const std::string& says) {
        auto changed = text();
        changed.replace(changed.find(from), from.size(), to);
        files["bad.fnt"] = changed;
        bad(open("bad.fnt"), code, says, "text.fnt with " + to);
    };
    broken("tiny.tga", "none.tga", ErrorCode::MissingInput, "none.tga");
    broken("tiny.tga", "../none.tga", ErrorCode::OutsideRoot, "");
    broken("width=4  height=4", "width=4  height=9", ErrorCode::Corrupt, "chars/65");
    broken("xadvance=6", "xadvance=wide", ErrorCode::Corrupt, "bad.fnt#line 6: bmfont: has a wrong xadvance");
    broken("xadvance=6 page=0", "xadvance=6 page=3", ErrorCode::Corrupt, "a page that the font does not have");
    broken("size=-8", "size=4000", ErrorCode::Unsupported, "larger than 2048");
    auto fewer = text();
    fewer.replace(fewer.find("count=4"), 7, "count=9");
    files["fewer.fnt"] = fewer;
    const auto cut = open("fewer.fnt");
    check(good(cut).bytes == tiny.bytes && cut.losses.size() == 1 && cut.losses[0].what.find("cut short") != std::string::npos, "missing characters are told");
    for (const char* name : {"xml.fnt", "binary.fnt"}) {
        const auto whole = files[name];
        files["cut.fnt"] = whole.substr(0, whole.size() - 9);
        check(!open("cut.fnt").value, std::string(name) + " cut short should not load");
    }
    // Colours have no place in text that takes the colour of its label.
    auto coloured = tga(drawing);
    coloured[18] = 0;
    files["tiny.tga"] = coloured;
    check(open("text.fnt").losses.size() == 1 && !open("text.fnt", {{"strict", "1"}}).value, "lost colours are told");
}
}

int main(int argc, char** argv) try {
    check(argc == 2, "usage: FontFormatTests <fixtures>");
    run(argv[1]);
    std::cout << "all font formats passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "failed: " << e.what() << '\n';
    return 1;
}
