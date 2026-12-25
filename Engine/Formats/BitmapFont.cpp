// BMFont (.fnt): a font as pictures of its characters, written as text, XML or binary. The pictures become outlines, so that
// labels, canvases, kerning and every size work as with other fonts.
#include "Module.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <haniya/import/Import.hpp>
#include <haniya/import/OutlineFont.hpp>
#include <haniya/render/Half.hpp>
#include <iterator>

namespace haniya::formats {
namespace {
struct Character {
    std::uint32_t code{};
    int x{}, y{}, width{}, height{}, xOffset{}, yOffset{}, advance{}, page{}, channels = 15;
};
struct Description {
    std::string face, field;
    int size{}, lineHeight{}, base{};
    int alpha = -1, red = -1;  // What these channels hold: 0 the characters, 1 their border, 2 both; -1 when the file does not say.
    bool foreignCodes = false;
    std::size_t promised = 0;  // Characters, as the file says.
    std::vector<std::string> pages;
    std::vector<Character> characters;
    std::vector<std::array<std::int64_t, 3>> kernings;
};

// A line of text or an element of XML: its name and its named values.
struct Line {
    std::string_view name;
    std::map<std::string, std::string, std::less<>> values;
    std::string where;

    std::string text(std::string_view key) const {
        const auto it = values.find(key);
        return it == values.end() ? std::string{} : it->second;
    }
    int number(std::string_view key, std::optional<int> without = {}) const {
        const auto it = values.find(key);
        if (it == values.end() && without) return *without;
        require(it != values.end(), where, ("has no " + std::string(key)).c_str());
        double v = 0;  // Some tools write fractions.
        const auto [end, wrong] = std::from_chars(it->second.data(), it->second.data() + it->second.size(), v);
        require(wrong == std::errc{} && end != it->second.data() && std::abs(v) < 1e9, where, ("has a wrong " + std::string(key)).c_str());
        return int(std::lround(v));
    }
};

std::string plain(std::string_view xml) {
    std::string out;
    for (std::size_t i = 0; i < xml.size(); ++i) {
        const auto end = xml[i] == '&' ? xml.find(';', i) : xml.npos;
        const auto name = end == xml.npos ? std::string_view{} : xml.substr(i + 1, end - i - 1);
        const char* known = name == "amp" ? "&" : name == "lt" ? "<" : name == "gt" ? ">" : name == "quot" ? "\"" : name == "apos" ? "'" : nullptr;
        if (known) out += known, i = end;
        else out += xml[i];
    }
    return out;
}

// name key=value key="with spaces" ..., until the text ends.
Line parsed(std::string_view text, bool xml, std::string where) {
    constexpr std::string_view space = " \t\r\n/";
    Line line;
    line.where = std::move(where);
    const auto nameEnd = std::min(text.find_first_of(space), text.size());
    line.name = text.substr(0, nameEnd);
    for (auto at = text.find_first_not_of(space, nameEnd); at != text.npos; at = text.find_first_not_of(space, at)) {
        const auto equal = text.find('=', at);
        if (equal == text.npos) break;
        auto from = equal + 1, to = from;
        if (from < text.size() && (text[from] == '"' || text[from] == '\'')) {
            to = text.find(text[from], from + 1);
            // letter=""" stands for a quotation mark in the text form.
            if (!xml && to == from + 1 && to + 1 < text.size() && text[to + 1] == '"') ++to;
            require(to != text.npos, line.where, "a quotation is not closed");
            ++from;
        } else to = std::min(text.find_first_of(" \t\r\n", from), text.size());
        auto key = text.substr(at, equal - at);
        key = key.substr(0, key.find_last_not_of(space) + 1);
        const auto value = text.substr(from, to - from);
        line.values.insert_or_assign(std::string(key), xml ? plain(value) : std::string(value));
        at = to + 1;
        if (at >= text.size()) break;
    }
    return line;
}

void add(Description& d, const Line& line) {
    if (line.name == "info") {
        d.face = line.text("face");
        d.size = std::abs(line.number("size", 0));
        d.foreignCodes = line.text("unicode") == "0" && !line.text("charset").empty();
    } else if (line.name == "common") {
        d.lineHeight = line.number("lineHeight");
        d.base = line.number("base");
        d.alpha = line.number("alphaChnl", -1), d.red = line.number("redChnl", -1);
    } else if (line.name == "distanceField") {
        d.field = line.text("fieldType");
    } else if (line.name == "page") {
        const auto id = line.number("id", int(d.pages.size()));
        require(id >= 0 && id < 65536, line.where, "has a wrong id");
        d.pages.resize(std::max(d.pages.size(), std::size_t(id) + 1));
        d.pages[std::size_t(id)] = line.text("file");
    } else if (line.name == "chars") {
        d.promised = std::size_t(std::max(line.number("count", 0), 0));
    } else if (line.name == "char") {
        d.characters.push_back({std::uint32_t(line.number("id")), line.number("x"), line.number("y"), line.number("width"), line.number("height"), line.number("xoffset"),
                                line.number("yoffset"), line.number("xadvance"), line.number("page", 0), line.number("chnl", 15)});
    } else if (line.name == "kerning") {
        d.kernings.push_back({line.number("first"), line.number("second"), line.number("amount")});
    }
}

Description fromText(std::string_view b) {
    Description d;
    int row = 0;
    for (std::size_t at = 0; at < b.size(); ++row) {
        const auto end = std::min(b.find('\n', at), b.size());
        auto text = b.substr(at, end - at);
        at = end + 1;
        const auto from = text.find_first_not_of(" \t\r\xEF\xBB\xBF");
        if (from != text.npos) add(d, parsed(text.substr(from), false, "line " + std::to_string(row + 1)));
    }
    return d;
}

Description fromXml(std::string_view b) {
    Description d;
    int row = 1;
    bool closed = false;
    for (std::size_t at = 0, open; (open = b.find('<', at)) != b.npos;) {
        row += int(std::count(b.begin() + std::ptrdiff_t(at), b.begin() + std::ptrdiff_t(open), '\n'));
        auto end = open + 1;  // A > in quotes is no end.
        for (char quote = 0; end < b.size() && (quote || b[end] != '>'); ++end)
            if (quote ? b[end] == quote : b[end] == '"' || b[end] == '\'') quote = quote ? '\0' : b[end];
        if (b.substr(open, 4) == "<!--") end = b.find("-->", open);
        require(end < b.size(), "line " + std::to_string(row), "the file ends inside an element");
        const auto text = b.substr(open + 1, end - open - 1);
        closed |= text == "/font";
        if (!text.empty() && text[0] != '/' && text[0] != '!' && text[0] != '?') add(d, parsed(text, true, "line " + std::to_string(row)));
        row += int(std::count(text.begin(), text.end(), '\n'));
        at = end;
    }
    require(closed, "font", "the file ends before the font does");
    return d;
}

Description fromBinary(std::string_view b) {
    Description d;
    require(b.size() > 4 && b[3] == 3, "header", "only version 3 of the binary form is known", ErrorCode::Unsupported);
    const auto number = [&](std::size_t at, int size, bool negative = false) {
        std::uint32_t v = 0;
        for (int i = size - 1; i >= 0; --i) v = v << 8 | std::uint8_t(b[at + std::size_t(i)]);
        return negative && size == 2 ? int(std::int16_t(v)) : int(v);
    };
    for (std::size_t at = 4; at < b.size();) {
        const auto where = "byte " + std::to_string(at);
        require(b.size() - at >= 5, where, "the file ends inside a block");
        const int kind = b[at];
        const auto size = std::size_t(std::uint32_t(number(at + 1, 4)));
        at += 5;
        require(size <= b.size() - at, where, "the file ends inside a block");
        const auto end = at + size;
        const auto text = [&](std::size_t from) { return std::string(b.substr(from, std::min(b.find('\0', from), end) - from)); };
        if (kind == 1) {
            require(size >= 14, where, "is too short");
            d.size = std::abs(number(at, 2, true));
            d.foreignCodes = !(number(at + 2, 1) & 0x40) && number(at + 3, 1);  // Bits are counted from the highest.
            d.face = text(at + 14);
        } else if (kind == 2) {
            require(size >= 15, where, "is too short");
            d.lineHeight = number(at, 2), d.base = number(at + 2, 2);
            d.alpha = number(at + 11, 1), d.red = number(at + 12, 1);
        } else if (kind == 3) {
            for (auto from = at; from < end; from += d.pages.back().size() + 1) d.pages.push_back(text(from));
        } else if (kind == 4) {
            for (auto c = at; c + 20 <= end; c += 20)
                d.characters.push_back({std::uint32_t(number(c, 4)), number(c + 4, 2), number(c + 6, 2), number(c + 8, 2), number(c + 10, 2), number(c + 12, 2, true), number(c + 14, 2, true),
                                        number(c + 16, 2, true), number(c + 18, 1), number(c + 19, 1)});
        } else if (kind == 5) {
            for (auto c = at; c + 10 <= end; c += 10) d.kernings.push_back({std::uint32_t(number(c, 4)), std::uint32_t(number(c + 4, 4)), number(c + 8, 2, true)});
        }
        at = end;
    }
    return d;
}

Description describe(std::string_view b) {
    auto d = b.starts_with("BMF") ? fromBinary(b) : b.find_first_not_of(" \t\r\n\xEF\xBB\xBF") != b.npos && b[b.find_first_not_of(" \t\r\n\xEF\xBB\xBF")] == '<' ? fromXml(b) : fromText(b);
    require(d.lineHeight > 0, "common", "the font does not say how high its lines are");
    require(!d.characters.empty(), "chars", "the font has no characters");
    require(!d.pages.empty(), "pages", "the font names no picture");
    if (!d.size) d.size = d.lineHeight;
    return d;
}

// The values of one page from 0 to 1, four for each texel.
struct Page {
    std::size_t width{}, height{};
    std::vector<float> values;
    bool transparent = false, coloured = false;
};
Page load(const Source& source, const std::string& file, const std::string& where, const Settings& settings, std::vector<Loss>& losses) {
    const auto path = take(assets::resolve(source.path, file));
    auto reading = settings;
    reading.usage = Usage::Data;
    auto image = readEmbedded(source, path, take(source.file(path)), where, reading, losses);
    if (render::traits(image.texture.format).compressed()) image = take(uncompress(image));
    const auto& t = image.texture;
    Page page{t.width, t.height, std::vector<float>(std::size_t(t.width) * t.height * 4, 1.f)};
    const auto channels = std::size_t(render::channels(t.format)), size = render::bytesPerTexel(t.format) / channels;
    for (std::size_t i = 0; i < std::size_t(t.width) * t.height; ++i) {
        for (std::size_t c = 0; c < channels; ++c) {
            const auto* from = t.pixels.data() + (i * channels + c) * size;
            auto& to = page.values[i * 4 + c];
            std::uint16_t half = 0;
            if (size == 1) to = float(*from) / 255;
            else if (size == 4) std::memcpy(&to, from, 4);
            else std::memcpy(&half, from, 2), to = render::fromHalf(half);
        }
        if (channels == 1) page.values[i * 4 + 1] = page.values[i * 4 + 2] = page.values[i * 4];
        const auto* v = &page.values[i * 4];
        page.transparent |= v[3] < .99f;
        page.coloured |= v[3] > .5f && std::max({v[0], v[1], v[2]}) - std::min({v[0], v[1], v[2]}) > .1f;
    }
    return page;
}

float covered(const float* v, const Description& d, const Page& page, int channels) {
    if (channels == 1 || channels == 2 || channels == 4 || channels == 8) return v[channels == 1 ? 2 : channels == 2 ? 1 : channels == 4 ? 0 : 3];
    if (d.field == "msdf" || d.field == "mtsdf") return std::max(std::min(v[0], v[1]), std::min(std::max(v[0], v[1]), v[2]));
    if (d.red == 0 && (d.alpha == 1 || d.alpha == 2)) return v[0];  // Alpha has a border around them too.
    return page.transparent ? v[3] : std::max({v[0], v[1], v[2]});
}

OutlineGlyph::Picture picture(const Page& page, const Character& c, int base) {
    OutlineGlyph::Picture out{c.xOffset, base - c.yOffset - c.height, c.width, c.height, {}};
    out.rgba.reserve(std::size_t(c.width) * std::size_t(c.height) * 4);
    for (int y = 0; y < c.height; ++y)
        for (int x = 0; x < c.width; ++x) {
            const auto* v = &page.values[(std::size_t(c.y + y) * page.width + std::size_t(c.x + x)) * 4];
            const float light = std::max({v[0], v[1], v[2]}), alpha = page.transparent ? v[3] : light;  // On black, black is nothing.
            for (std::size_t k = 0; k < 3; ++k) out.rgba.push_back(std::uint8_t(std::lround(std::clamp(page.transparent ? v[k] : light > 0 ? v[k] / light : 0.f, 0.f, 1.f) * 255)));
            out.rgba.push_back(std::uint8_t(std::lround(std::clamp(alpha, 0.f, 1.f) * 255)));
        }
    return out;
}
}

assets::Scan scanBitmapFont(std::string_view bytes) {
    assets::Scan out;
    for (auto& page : describe(bytes).pages) out.references.push_back({"pages", std::move(page), assets::Kind::Image});
    return out;
}

FontAsset readBitmapFont(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    const auto d = describe(source.bytes);
    std::vector<Page> pages;
    for (std::size_t i = 0; i < d.pages.size(); ++i) {
        const auto where = "pages/" + std::to_string(i);
        pages.push_back(load(source, d.pages[i], where, settings, losses));
    }
    const bool packed = std::any_of(d.characters.begin(), d.characters.end(), [](const Character& c) { return c.channels != 15 && c.channels != 0; });
    const bool coloured = d.field.empty() && !packed && std::any_of(pages.begin(), pages.end(), [](const Page& p) { return p.coloured; });
    if (!coloured && d.red == 0 && (d.alpha == 1 || d.alpha == 2)) losses.push_back({"common", "the border around the characters is left out"});
    if (d.foreignCodes && std::any_of(d.characters.begin(), d.characters.end(), [](const Character& c) { return c.code > 127 && c.code != UINT32_MAX; }))
        losses.push_back({"info", "its characters have the numbers of an old character set, which are taken for Unicode"});

    if (d.characters.size() < d.promised)
        losses.push_back({"chars", "the file says " + std::to_string(d.promised) + " characters and has " + std::to_string(d.characters.size()) + "; it may be cut short"});

    // Enough units for a smooth outline, and whole numbers for the edges of texels.
    const int unit = std::clamp(2048 / d.size, 8, 128);
    OutlineFont font;
    font.family = d.face;
    font.unitsPerEm = d.size * unit;
    require(font.unitsPerEm >= 16 && font.unitsPerEm <= 16384, "info", "the characters are larger than 2048 pixels", ErrorCode::Unsupported);
    font.ascender = d.base * unit;
    font.descender = (d.base - d.lineHeight) * unit;
    if (coloured) font.pixelsPerEm = d.size;
    font.glyphs.emplace_back().advance = d.size * unit / 2;
    for (const auto& c : d.characters) {
        const auto where = "chars/" + (c.code == UINT32_MAX ? "missing" : std::to_string(c.code));
        OutlineGlyph glyph;
        glyph.advance = c.advance * unit;
        if (c.width > 0 && c.height > 0) {
            require(c.page >= 0 && std::size_t(c.page) < pages.size(), where, "is on a page that the font does not have");
            const auto& page = pages[std::size_t(c.page)];
            require(c.x >= 0 && c.y >= 0 && std::size_t(c.x) + std::size_t(c.width) <= page.width && std::size_t(c.y) + std::size_t(c.height) <= page.height, where,
                    "lies outside of its picture; does the picture belong to this file?");
            if (coloured) glyph.picture = picture(page, c, d.base);
            std::vector<float> values;
            values.reserve(std::size_t(c.width) * std::size_t(c.height));
            for (int y = 0; y < c.height; ++y)
                for (int x = 0; x < c.width; ++x) values.push_back(covered(&page.values[(std::size_t(c.y + y) * page.width + std::size_t(c.x + x)) * 4], d, page, c.channels));
            for (const auto& contour : outline(values, std::size_t(c.width), std::size_t(c.height))) {
                std::vector<FontPoint> corners;
                for (const auto& [x, y] : contour) {
                    const FontPoint p{int(std::lround((float(c.xOffset) + x) * float(unit))), int(std::lround((float(d.base - c.yOffset) - y) * float(unit)))};
                    if (corners.empty() || corners.back() != p) corners.push_back(p);
                }
                while (corners.size() > 1 && corners.back() == corners.front()) corners.pop_back();
                if (corners.size() > 2) glyph.contours.push_back(std::move(corners));
            }
        }
        if (c.code == UINT32_MAX) font.glyphs[0] = std::move(glyph);
        else {
            require(c.code <= 0x10FFFF, where, "is no character");
            if (font.characters.emplace(c.code, std::uint32_t(font.glyphs.size())).second) font.glyphs.push_back(std::move(glyph));
        }
    }
    for (const auto& [first, second, amount] : d.kernings) {
        const auto a = font.characters.find(std::uint32_t(first)), b = font.characters.find(std::uint32_t(second));
        if (a != font.characters.end() && b != font.characters.end() && amount) font.kerning[{a->second, b->second}] = int(amount) * unit;
    }
    auto out = readFont(write(font), settings);
    out.sourceFormat = "bmfont";
    return out;
}
}
