// TrueType and OpenType files and collections. The text library shapes and rasterizes; this only
// checks that the file is whole and finds the chosen face.
#include "Readers.hpp"

namespace haniya::importers {
namespace {
struct Bytes {
    std::string_view data;
    std::uint32_t u8(std::size_t at) const { return static_cast<unsigned char>(data[at]); }
    std::uint32_t u16(std::size_t at) const { return u8(at) << 8 | u8(at + 1); }
    std::uint32_t u32(std::size_t at) const { return u16(at) << 16 | u16(at + 2); }
    bool has(std::size_t at, std::size_t size) const { return at <= data.size() && size <= data.size() - at; }
};

// The family from a name table: Windows names in UTF-16 or Macintosh Roman ones.
std::string family(const Bytes& b, std::size_t table, std::size_t size) {
    if (size < 6) return {};
    const auto count = b.u16(table + 2), strings = b.u16(table + 4);
    std::string best;
    for (std::uint32_t i = 0; i < count && 6 + std::size_t(i + 1) * 12 <= size; ++i) {
        const auto record = table + 6 + std::size_t(i) * 12;
        const auto platform = b.u16(record), language = b.u16(record + 4), id = b.u16(record + 6), length = b.u16(record + 8);
        const auto from = strings + b.u16(record + 10);
        if (id != 1 || std::size_t(from) + length > size) continue;
        std::string name;
        bool plain = true;
        const std::size_t step = platform == 1 ? 1 : 2;
        for (std::size_t k = 0; k + step <= length; k += step) {
            const auto c = step == 1 ? b.u8(table + from + k) : b.u16(table + from + k);
            plain &= c >= 32 && c < 127;
            name += char(c);
        }
        if (!plain || name.empty()) continue;
        if (best.empty() || (platform == 3 && language == 0x409)) best = std::move(name);
    }
    return best;
}

// What one font of the file consists of. Fails when a table is not all there.
struct Face {
    bool cff = false;
    std::string family;
};
Face inspect(const Bytes& b, std::size_t start) {
    require(b.has(start, 12), "header", "the font ends inside its header");
    Face face;
    face.cff = b.data.substr(start, 4) == "OTTO";
    const auto tables = b.u16(start + 4);
    require(tables && b.has(start + 12, std::size_t(tables) * 16), "tables", "the table list is cut short");
    bool head = false, cmap = false, outlines = false;
    for (std::uint32_t i = 0; i < tables; ++i) {
        const auto record = start + 12 + std::size_t(i) * 16;
        const auto tag = b.data.substr(record, 4);
        const std::size_t offset = b.u32(record + 8), length = b.u32(record + 12);
        if (!b.has(offset, length)) fail(ErrorCode::Corrupt, "tables/" + std::string(tag), "the file ends before this table does");
        head |= tag == "head";
        cmap |= tag == "cmap";
        outlines |= tag == "glyf" || tag == "CFF " || tag == "CFF2";
        if (tag == "name") face.family = family(b, offset, length);
    }
    require(head && cmap, "tables", "the font has no head or cmap table");
    require(outlines, "tables", "only fonts with outlines are supported, not bitmap-only ones", ErrorCode::Unsupported);
    return face;
}
}

FontAsset readFont(std::string_view bytes, const Settings& settings) {
    const Bytes b{bytes};
    FontAsset font;
    font.face = settings.face;
    require(b.has(0, 12), "header", "the font ends inside its header");
    const bool collection = bytes.substr(0, 4) == "ttcf";
    if (collection) {
        font.faces = b.u32(8);
        require(font.faces && b.has(12, std::size_t(font.faces) * 4), "header", "the collection's font list is cut short");
    }
    if (font.face >= font.faces)
        fail(ErrorCode::OutOfRange, "face", "the file has " + std::to_string(font.faces) + " font(s); face counts from 0 and is " + std::to_string(font.face));
    for (std::uint32_t i = 0; i < font.faces; ++i) {
        auto face = inspect(b, collection ? b.u32(12 + std::size_t(i) * 4) : 0);
        if (i != font.face) continue;
        font.sourceFormat = collection ? (face.cff ? "otc" : "ttc") : (face.cff ? "otf" : "ttf");
        font.family = std::move(face.family);
    }
    font.bytes.assign(bytes.begin(), bytes.end());
    return font;
}
}
