// WOFF and WOFF2: the tables of a TrueType or OpenType font, compressed. What comes out is that font.
#include "Module.hpp"
#include <algorithm>
#include <cstring>
#include <haniya/import/OutlineFont.hpp>
#include <libdeflate.h>
#include <memory>
#include <woff2/decode.h>

namespace haniya::formats {
FontAsset readBitmapFont(const Source&, const Settings&, std::vector<Loss>&);
assets::Scan scanBitmapFont(std::string_view bytes);
namespace {
std::uint32_t number(std::string_view b, std::size_t at, int bytes = 4) {
    std::uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v = v << 8 | std::uint8_t(b[at + std::size_t(i)]);
    return v;
}

Value woff(const Source& source, const Settings& settings, std::vector<Loss>&) {
    const auto b = source.bytes;
    require(b.size() >= 44, "header", "the font ends inside its header");
    require(number(b, 8) == b.size(), "header", "the file is not as long as it says");
    const auto count = number(b, 12, 2);
    require(count && 44 + std::size_t(count) * 20 <= b.size(), "tables", "the table list is cut short");
    std::unique_ptr<libdeflate_decompressor, decltype(&libdeflate_free_decompressor)> inflate(libdeflate_alloc_decompressor(), libdeflate_free_decompressor);
    std::vector<Table> tables;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto record = 44 + std::size_t(i) * 20;
        Table table{std::string(b.substr(record, 4)), {}};
        const std::size_t offset = number(b, record + 4), packed = number(b, record + 8), size = number(b, record + 12);
        const auto where = "tables/" + table.tag;
        require(offset <= b.size() && packed <= b.size() - offset && packed <= size, where, "the file ends before this table does");
        if (auto error = settings.limit.check(where, double(size))) throw *error;
        table.bytes.resize(size);
        if (packed == size) std::copy_n(b.data() + offset, size, table.bytes.begin());
        else require(libdeflate_zlib_decompress(inflate.get(), b.data() + offset, packed, table.bytes.data(), size, nullptr) == LIBDEFLATE_SUCCESS, where, "the compressed data is damaged");
        tables.push_back(std::move(table));
    }
    auto font = readFont(fontFile(number(b, 4), std::move(tables)), settings);
    font.sourceFormat = "woff";
    return font;
}

Value woff2(const Source& source, const Settings& settings, std::vector<Loss>&) {
    std::string bytes;
    ::woff2::WOFF2StringOut out(&bytes);
    out.SetMaxSize(settings.limit.bytes);
    if (!::woff2::ConvertWOFF2ToTTF(reinterpret_cast<const std::uint8_t*>(source.bytes.data()), source.bytes.size(), &out))
        fail(ErrorCode::Corrupt, {}, "the font is damaged or not all there");
    bytes.resize(std::min(bytes.size(), out.Size()));
    auto font = readFont(bytes, settings);
    font.sourceFormat = "woff2";
    return font;
}

Value bitmap(const Source& source, const Settings& settings, std::vector<Loss>& losses) { return readBitmapFont(source, settings, losses); }
constexpr Reader all[] = {{"woff", woff}, {"woff2", woff2}, {"bmfont", bitmap, scanBitmapFont}};
}
const std::span<const Reader> readers = all;
}
