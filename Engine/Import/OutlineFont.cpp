#include "Readers.hpp"
#include <haniya/import/OutlineFont.hpp>
#include <algorithm>
#include <cmath>
#include <utility>

extern "C" int haniyaWritePng(void (*write)(void* to, void* data, int size), void* to, int width, int height, const void* rgba);

namespace haniya::importers {
namespace {
struct Out {
    std::vector<std::uint8_t> bytes;
    Out& n(std::int64_t v, int size) {
        for (int i = size - 1; i >= 0; --i) bytes.push_back(std::uint8_t(v >> (i * 8)));
        return *this;
    }
    Out& u16(std::int64_t v) { return n(v, 2); }
    Out& u32(std::int64_t v) { return n(v, 4); }
};
void padded(std::vector<std::uint8_t>& b) { b.resize((b.size() + 3) / 4 * 4); }

// The pictures as PNG files, all of one size.
std::vector<std::uint8_t> sbix(const OutlineFont& font) {
    Out table, places, data;
    table.u16(1).u16(1).u32(1).u32(12).u16(font.pixelsPerEm).u16(72);
    const auto first = 4 + (font.glyphs.size() + 1) * 4;
    for (const auto& glyph : font.glyphs) {
        places.u32(std::int64_t(first + data.bytes.size()));
        if (!glyph.picture) continue;
        const auto& p = *glyph.picture;
        data.u16(p.left).u16(p.bottom);
        for (const char c : {'p', 'n', 'g', ' '}) data.n(c, 1);
        haniyaWritePng([](void* to, void* from, int size) {
            auto& out = *static_cast<std::vector<std::uint8_t>*>(to);
            out.insert(out.end(), static_cast<std::uint8_t*>(from), static_cast<std::uint8_t*>(from) + size);
        }, &data.bytes, p.width, p.height, p.rgba.data());
    }
    places.u32(std::int64_t(first + data.bytes.size()));
    for (const auto* part : {&places, &data}) table.bytes.insert(table.bytes.end(), part->bytes.begin(), part->bytes.end());
    return table.bytes;
}
}

std::string fontFile(std::uint32_t flavour, std::vector<Table> tables) {
    std::sort(tables.begin(), tables.end(), [](const Table& a, const Table& b) { return a.tag < b.tag; });
    int steps = 0;
    while (std::size_t(2) << steps <= tables.size()) ++steps;
    Out head;
    head.u32(flavour).u16(std::int64_t(tables.size())).u16(16ll << steps).u16(steps).u16(std::int64_t(tables.size()) * 16 - (16ll << steps));
    std::size_t at = 12 + tables.size() * 16;
    for (auto& table : tables) {
        const auto size = table.bytes.size();
        padded(table.bytes);
        std::uint32_t sum = 0;
        for (std::size_t i = 0; i < table.bytes.size(); ++i) sum += std::uint32_t(table.bytes[i]) << (24 - i % 4 * 8);
        for (const char c : table.tag) head.n(c, 1);
        head.u32(sum).u32(std::int64_t(at)).u32(std::int64_t(size));
        at += table.bytes.size();
    }
    std::string file(head.bytes.begin(), head.bytes.end());
    for (const auto& table : tables) file.append(table.bytes.begin(), table.bytes.end());
    return file;
}

std::string write(const OutlineFont& font) {
    const auto fits = [](int v, const std::string& where) {
        require(v >= INT16_MIN && v <= INT16_MAX, where, "is larger than a font can say", ErrorCode::OutOfRange);
        return v;
    };
    require(font.glyphs.size() <= UINT16_MAX, "chars", "a font has at most 65535 glyphs", ErrorCode::OutOfRange);
    Out glyf, loca, hmtx;
    std::array<int, 4> all{INT16_MAX, INT16_MAX, INT16_MIN, INT16_MIN};
    std::size_t mostPoints = 0, mostContours = 0;
    int widest = 0;
    for (std::size_t g = 0; g < font.glyphs.size(); ++g) {
        const auto& glyph = font.glyphs[g];
        const auto where = "glyphs/" + std::to_string(g);
        loca.u32(std::int64_t(glyf.bytes.size()));
        std::array<int, 4> box{INT16_MAX, INT16_MAX, INT16_MIN, INT16_MIN};
        std::size_t points = 0;
        for (const auto& contour : glyph.contours) {
            points += contour.size();
            for (const auto& p : contour) box = {std::min(box[0], fits(p.x, where)), std::min(box[1], fits(p.y, where)), std::max(box[2], p.x), std::max(box[3], p.y)};
        }
        const int advance = std::clamp<int>(glyph.advance, 0, UINT16_MAX);
        widest = std::max(widest, advance);
        hmtx.u16(advance).u16(points ? box[0] : 0);
        if (!points) continue;
        require(points <= UINT16_MAX && glyph.contours.size() <= INT16_MAX, where, "has more corners than a font can hold", ErrorCode::OutOfRange);
        mostPoints = std::max(mostPoints, points), mostContours = std::max(mostContours, glyph.contours.size());
        all = {std::min(all[0], box[0]), std::min(all[1], box[1]), std::max(all[2], box[2]), std::max(all[3], box[3])};
        glyf.u16(std::int64_t(glyph.contours.size())).u16(box[0]).u16(box[1]).u16(box[2]).u16(box[3]);
        std::size_t end = 0;
        for (const auto& contour : glyph.contours) glyf.u16(std::int64_t(end += contour.size()) - 1);
        glyf.u16(0);  // No instructions.
        for (const auto& contour : glyph.contours)
            for (const auto& p : contour) glyf.n(!p.control, 1);  // On the curve or not, each with 16 bits to go in x and y.
        for (const auto axis : {&FontPoint::x, &FontPoint::y}) {
            int last = 0;
            for (const auto& contour : glyph.contours)
                for (const auto& p : contour) glyf.u16(fits(p.*axis - last, where)), last = p.*axis;
        }
        padded(glyf.bytes);
    }
    loca.u32(std::int64_t(glyf.bytes.size()));
    if (!mostPoints) all = {};

    Out head, hhea, maxp, cmap, name, kern;
    head.u32(0x00010000).u32(0x00010000).u32(0).u32(0x5F0F3CF5).u16(3).u16(font.unitsPerEm).u32(0).u32(0).u32(0).u32(0);
    head.u16(all[0]).u16(all[1]).u16(all[2]).u16(all[3]).u16(0).u16(8).u16(2).u16(1).u16(0);
    hhea.u32(0x00010000).u16(fits(font.ascender, "base")).u16(fits(font.descender, "lineHeight")).u16(0).u16(widest).u16(0).u16(0).u16(all[2]).u16(1).u16(0).u16(0).u32(0).u32(0).u16(0).u16(std::int64_t(font.glyphs.size()));
    maxp.u32(0x00010000).u16(std::int64_t(font.glyphs.size())).u16(std::int64_t(mostPoints)).u16(std::int64_t(mostContours)).u16(0).u16(0).u16(1);
    for (int i = 0; i < 8; ++i) maxp.u16(0);

    std::vector<std::array<std::uint32_t, 3>> groups;  // First and last character, first glyph.
    for (const auto& [character, glyph] : font.characters) {
        if (!groups.empty() && character == groups.back()[1] + 1 && glyph == groups.back()[2] + character - groups.back()[0]) ++groups.back()[1];
        else groups.push_back({character, character, glyph});
    }
    cmap.u16(0).u16(1).u16(3).u16(10).u32(12).u16(12).u16(0).u32(std::int64_t(16 + groups.size() * 12)).u32(0).u32(std::int64_t(groups.size()));
    for (const auto& g : groups) cmap.u32(g[0]).u32(g[1]).u32(g[2]);

    name.u16(0).u16(1).u16(18).u16(3).u16(1).u16(0x409).u16(1).u16(std::int64_t(font.family.size() * 2)).u16(0);
    for (const char c : font.family) name.u16(std::uint8_t(c));
    std::vector<Table> tables{{"head", head.bytes}, {"hhea", hhea.bytes}, {"maxp", maxp.bytes}, {"hmtx", hmtx.bytes}, {"cmap", cmap.bytes}, {"name", name.bytes}, {"loca", loca.bytes}, {"glyf", glyf.bytes}};
    if (font.pixelsPerEm) tables.push_back({"sbix", sbix(font)});
    if (!font.kerning.empty()) {
        constexpr std::size_t part = 10000;  // The length of a subtable has 16 bits.
        kern.u16(0).u16(std::int64_t((font.kerning.size() + part - 1) / part));
        auto next = font.kerning.begin();
        for (std::size_t left = font.kerning.size(); left;) {
            const auto pairs = std::min(left, part);
            int steps = 0;
            while (std::size_t(2) << steps <= pairs) ++steps;
            kern.u16(0).u16(std::int64_t(14 + pairs * 6)).u16(1).u16(std::int64_t(pairs)).u16(6ll << steps).u16(steps).u16(std::int64_t(pairs) * 6 - (6ll << steps));
            for (std::size_t i = 0; i < pairs; ++i, ++next) kern.u16(next->first.first).u16(next->first.second).u16(fits(next->second, "kernings"));
            left -= pairs;
        }
        tables.push_back({"kern", kern.bytes});
    }
    return fontFile(0x00010000, std::move(tables));
}

namespace {
using Contours = std::vector<std::vector<std::array<float, 2>>>;
// Around texels: right along the top of one, down its right side, and so on. Where two meet at a corner, they stay apart.
Contours steps(const std::vector<float>& values, std::size_t w, std::size_t h) {
    const auto on = [&](std::ptrdiff_t x, std::ptrdiff_t y) { return x >= 0 && y >= 0 && x < std::ptrdiff_t(w) && y < std::ptrdiff_t(h) && values[std::size_t(y) * w + std::size_t(x)] > .5f; };
    std::vector<std::uint8_t> leaving((w + 1) * (h + 1));  // Bits: right, down, left, up.
    const auto at = [&](std::size_t x, std::size_t y) -> std::uint8_t& { return leaving[y * (w + 1) + x]; };
    for (std::size_t y = 0; y < h; ++y)
        for (std::size_t x = 0; x < w; ++x) {
            const auto i = std::ptrdiff_t(x), j = std::ptrdiff_t(y);
            if (!on(i, j)) continue;
            if (!on(i, j - 1)) at(x, y) |= 1;
            if (!on(i + 1, j)) at(x + 1, y) |= 2;
            if (!on(i, j + 1)) at(x + 1, y + 1) |= 4;
            if (!on(i - 1, j)) at(x, y + 1) |= 8;
        }
    Contours out;
    for (std::size_t start = 0; start < leaving.size(); ++start)
        while (leaving[start]) {
            auto& contour = out.emplace_back();
            std::size_t x = start % (w + 1), y = start / (w + 1);
            int before = -1, first = 0;
            while (!(leaving[start] >> first & 1)) ++first;
            for (;;) {
                auto& ways = at(x, y);
                const bool home = before >= 0 && &ways == &leaving[start];
                int way = first;
                if (before >= 0) for (const int turn : {1, 0, 3}) if (way = (before + turn) % 4; ways >> way & 1 || (home && way == first)) break;
                if (home && way == first) break;
                ways = std::uint8_t(ways & ~(1 << way));
                if (way != before) contour.push_back({float(x), float(y)});
                before = way;
                if (way == 0) ++x; else if (way == 1) ++y; else if (way == 2) --x; else --y;
            }
        }
    return out;
}
}

Contours outline(const std::vector<float>& values, std::size_t w, std::size_t h) {
    if (std::all_of(values.begin(), values.end(), [](float v) { return v < .02f || v > .98f; })) return steps(values, w, h);
    // Marching squares between the middles of texels, with a border of nothing around them.
    const auto value = [&](std::size_t x, std::size_t y) { return x && y && x <= w && y <= h ? values[(y - 1) * w + x - 1] : 0.f; };
    const std::size_t across = w + 2, none = SIZE_MAX;
    std::vector<std::size_t> next(across * (h + 2) * 2, none);  // Crossings right of a middle, then those below it.
    for (std::size_t y = 0; y <= h; ++y)
        for (std::size_t x = 0; x <= w; ++x) {
            const std::array<float, 4> corner{value(x, y), value(x + 1, y), value(x + 1, y + 1), value(x, y + 1)};
            const std::size_t here = (y * across + x) * 2;
            const std::array<std::size_t, 4> edge{here, here + 3, here + across * 2, here + 1};  // Top, right, bottom, left.
            std::array<int, 4> crossing{};  // 1 leaves what is inside, going around clockwise; -1 enters it.
            int count = 0;
            for (std::size_t i = 0; i < 4; ++i) {
                const bool a = corner[i] > .5f, b = corner[(i + 1) % 4] > .5f;
                crossing[i] = int(a) - int(b);
                count += a != b;
            }
            const bool joined = count == 4 && corner[0] + corner[1] + corner[2] + corner[3] > 2;
            for (std::size_t i = 0; i < 4; ++i) {
                if (crossing[i] != 1) continue;
                auto to = i;
                do to = (to + (joined ? 1 : 3)) % 4; while (crossing[to] != -1);
                next[edge[i]] = edge[to];
            }
        }
    const auto place = [&](std::size_t e) -> std::array<float, 2> {
        const std::size_t x = e / 2 % across, y = e / 2 / across;
        const float a = value(x, y), b = e % 2 ? value(x, y + 1) : value(x + 1, y), t = (.5f - a) / (b - a);
        return {float(x) - .5f + (e % 2 ? 0 : t), float(y) - .5f + (e % 2 ? t : 0)};
    };
    Contours out;
    for (std::size_t start = 0; start < next.size(); ++start) {
        if (next[start] == none) continue;
        auto& contour = out.emplace_back();
        for (auto e = start; next[e] != none;) {
            contour.push_back(place(e));
            e = std::exchange(next[e], none);
        }
    }
    return out;
}
}
