// KTX of both versions. In KTX2 the texels may be packed again, by Zstandard, zlib or Basis Universal.
#include "Container.hpp"
#include <algorithm>
#include <basisu_transcoder.h>
#include <cstring>
#include <map>
#include <zstd.h>

extern "C" int stbi_zlib_decode_buffer(char* to, int size, const char* from, int length);

namespace haniya::formats {
namespace {
std::uint32_t swapped(std::uint32_t v) { return v >> 24 | (v >> 8 & 0xFF00) | (v << 8 & 0xFF0000) | v << 24; }

struct Gl { std::uint32_t gl, vk; };
constexpr Gl sized_[]{{0x8229, 9}, {0x822B, 16}, {0x8051, 23}, {0x8058, 37}, {0x8C41, 29}, {0x8C43, 43}, {0x8F94, 10}, {0x8F95, 17}, {0x8F96, 24}, {0x8F97, 38}, {0x822A, 70},
    {0x822C, 77}, {0x8054, 84}, {0x805B, 91}, {0x822D, 76}, {0x822F, 83}, {0x881B, 90}, {0x881A, 97}, {0x822E, 100}, {0x8230, 103}, {0x8815, 106}, {0x8814, 109},
    {0x8059, 64}, {0x8C3A, 122}, {0x8C3D, 123}, {0x8D62, 4}, {0x8056, 2}, {0x8057, 6}, {0x8232, 13}, {0x8231, 14}, {0x8238, 20}, {0x8237, 21}, {0x8D7C, 41},
    {0x8D8E, 42}, {0x8234, 74}, {0x8233, 75}, {0x823A, 81}, {0x8239, 82}, {0x8D76, 95}, {0x8D88, 96}, {0x8236, 98}, {0x8235, 99}, {0x823C, 101}, {0x823B, 102},
    {0x8D70, 107}, {0x8D82, 108}, {0x83F0, 131}, {0x83F1, 133}, {0x83F2, 135}, {0x83F3, 137}, {0x8C4C, 132}, {0x8C4D, 134}, {0x8C4E, 136}, {0x8C4F, 138},
    {0x8DBB, 139}, {0x8DBC, 140}, {0x8DBD, 141}, {0x8DBE, 142}, {0x8E8F, 143}, {0x8E8E, 144}, {0x8E8C, 145}, {0x8E8D, 146}, {0x8D64, 147}, {0x9274, 147},
    {0x9275, 148}, {0x9276, 149}, {0x9277, 150}, {0x9278, 151}, {0x9279, 152}, {0x9270, 153}, {0x9271, 154}, {0x9272, 155}, {0x9273, 156}};

Stored ofGl(std::uint32_t internal, std::uint32_t format, std::uint32_t type) {
    for (const auto& each : sized_) if (each.gl == internal) return stored(each.vk);
    if (internal >= 0x93B0 && internal <= 0x93BD) return stored(157 + (internal - 0x93B0) * 2);
    if (internal >= 0x93D0 && internal <= 0x93DD) return stored(158 + (internal - 0x93D0) * 2);
    const auto any = [&](std::initializer_list<std::uint32_t> all) { return std::find(all.begin(), all.end(), internal) != all.end(); };
    const bool gray = any({0x1909, 0x8040, 0x8C46, 0x8C47}), both = any({0x190A, 0x8045, 0x8C44, 0x8C45}), alpha = any({0x1906, 0x803C});
    if (type == 0x1401 && (gray || both || alpha)) {
        Stored out;
        out.gray = !alpha;
        out.bytes = both ? 2 : 1;
        out.masks[0] = alpha ? 0 : 0xFF;
        out.masks[3] = both ? 0xFF00 : alpha ? 0xFF : 0;
        return out;
    }
    if (type == 0x1401) {  // Formats without a size, as OpenGL ES 2 has them.
        if (format == 0x1903) return stored(9);
        if (format == 0x8227) return stored(16);
        if (format == 0x1907) return stored(23);
        if (format == 0x1908) return stored(37);
        if (format == 0x80E1) return stored(44);
    }
    fail(ErrorCode::Unsupported, "header/glInternalFormat", "OpenGL format " + std::to_string(internal) + " is not for textures that are shown");
}

std::map<std::string, std::string, std::less<>> pairsOf(std::string_view data, bool swap) {
    std::map<std::string, std::string, std::less<>> out;
    while (data.size() >= 4) {
        std::uint32_t size = 0;
        std::memcpy(&size, data.data(), 4);
        if (swap) size = swapped(size);
        require(size <= data.size() - 4, "header/keyValueData", "ends too early");
        const auto pair = data.substr(4, size);
        const auto end = pair.find('\0');
        require(end != pair.npos, "header/keyValueData", "a key has no end");
        auto value = pair.substr(end + 1);
        if (value.ends_with('\0')) value.remove_suffix(1);
        out.emplace(pair.substr(0, end), value);
        data.remove_prefix(std::min(data.size(), 4 + (std::size_t(size) + 3) / 4 * 4));
    }
    return out;
}
}

Value readKtx(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    const auto bytes = source.bytes;
    require(bytes.size() >= 64, "header", "the file ends before its header does");
    std::uint32_t h[13];
    std::memcpy(h, bytes.data() + 12, sizeof h);
    const bool swap = h[0] == 0x01020304;
    require(swap || h[0] == 0x04030201, "header/endianness", "is neither of the two");
    if (swap) for (auto& each : h) each = swapped(each);
    const auto texels = ofGl(h[4], h[3], h[1]);
    Shape shape;
    shape.width = h[6];
    shape.height = std::max(1u, h[7]);
    shape.depth = std::max(1u, h[8]);
    shape.array = h[9] > 0;
    shape.layers = std::max(1u, h[9]);
    shape.faces = h[10];
    shape.levels = std::max(1u, h[11]);
    require(h[12] <= bytes.size() - 64, "header/keyValueData", "ends too early");
    const auto pairs = pairsOf(bytes.substr(64, h[12]), swap);
    const auto turned = pairs.find("KTXorientation");
    shape.upsideDown = turned != pairs.end() && turned->second.find("T=u") != std::string::npos;

    // Each level is a size and all pictures of that level. Rows of plain texels begin at multiples of 4 bytes.
    std::vector<std::uint64_t> starts;
    std::uint64_t at = 64 + std::uint64_t(h[12]);
    const auto rowOf = [&](std::uint32_t w) { return texels.blockWidth > 1 ? storedBytes(texels, w, 1) : (std::uint64_t(w) * texels.bytes + 3) / 4 * 4; };
    const auto pictureOf = [&](std::uint32_t l) {
        const auto rows = (std::max(1u, shape.height >> l) + texels.blockHeight - 1) / texels.blockHeight;
        return rowOf(std::max(1u, shape.width >> l)) * rows * std::max(1u, shape.depth >> l);
    };
    require(shape.levels <= 32 && shape.faces <= 6 && shape.layers <= 65536, "header", "invalid counts");
    for (std::uint32_t l = 0; l < shape.levels; ++l) {
        starts.push_back(at + 4);
        at += 4 + (pictureOf(l) + 3) / 4 * 4 * shape.layers * shape.faces;
    }
    std::vector<std::string> kept;  // Pictures that had to be copied.
    kept.reserve(std::size_t(shape.levels) * shape.layers * shape.faces);
    return assemble(texels, shape, [&](std::uint32_t level, std::uint32_t layer, std::uint32_t face, std::uint64_t size) -> std::string_view {
        const auto one = pictureOf(level), from = starts[level] + (one + 3) / 4 * 4 * (std::uint64_t(layer) * shape.faces + face);
        require(from <= bytes.size() && one <= bytes.size() - from, "levels/" + std::to_string(level), "the file ends before the texture does");
        const auto stored = bytes.substr(std::size_t(from), std::size_t(one));
        const auto w = std::max(1u, shape.width >> level);
        const auto row = std::size_t(texels.blockWidth > 1 ? rowOf(w) : std::uint64_t(w) * texels.bytes), padded = std::size_t(rowOf(w));
        if (row == padded && (!swap || h[2] <= 1)) return stored;
        auto& copy = kept.emplace_back();
        copy.reserve(std::size_t(size));
        for (std::size_t y = 0; y < stored.size(); y += padded) copy.append(stored, y, row);
        if (swap && (h[2] == 2 || h[2] == 4))
            for (std::size_t i = 0; i + h[2] <= copy.size(); i += h[2]) std::reverse(copy.begin() + std::ptrdiff_t(i), copy.begin() + std::ptrdiff_t(i + h[2]));
        return copy;
    }, settings, losses);
}

Value readKtx2(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    const auto bytes = source.bytes;
    require(bytes.size() >= 80, "header", "the file ends before its header does");
    std::uint32_t h[17];
    std::memcpy(h, bytes.data() + 12, sizeof h);
    Shape shape;
    shape.width = h[2];
    shape.height = std::max(1u, h[3]);
    shape.depth = std::max(1u, h[4]);
    shape.array = h[5] > 0;
    shape.layers = std::max(1u, h[5]);
    shape.faces = h[6];
    shape.levels = std::max(1u, h[7]);
    const auto scheme = h[8];
    require(shape.levels <= 32 && shape.faces <= 6 && shape.layers <= 65536, "header", "invalid counts");
    struct Level { std::uint64_t at, size, unpacked; };
    std::vector<Level> levels(shape.levels);
    require(bytes.size() >= 80 + levels.size() * sizeof(Level), "header/levels", "the file ends before its header does");
    std::memcpy(levels.data(), bytes.data() + 80, levels.size() * sizeof(Level));
    require(std::uint64_t(h[11]) + h[12] <= bytes.size(), "header/keyValueData", "ends too early");
    const auto pairs = pairsOf(bytes.substr(h[11], h[12]), false);
    if (const auto turned = pairs.find("KTXorientation"); turned != pairs.end()) shape.upsideDown = turned->second.size() > 1 && turned->second[1] == 'u';
    if (const auto swizzle = pairs.find("KTXswizzle"); swizzle != pairs.end() && swizzle->second != "rgba" && swizzle->second != "rgb1")
        losses.push_back({"header/KTXswizzle", "channels are not swapped the way \"" + swizzle->second + "\" says"});

    std::vector<std::string> kept(shape.levels);
    Stored texels;
    std::vector<std::vector<std::string>> made;  // By level, then layer and face.
    if (h[0] == 0) {  // Basis Universal: turned into what the GPU reads.
        require(bytes.size() <= UINT32_MAX, "header", "Basis textures are read up to 4 GiB", ErrorCode::OutOfRange);
        basist::basisu_transcoder_init();
        basist::ktx2_transcoder basis;
        require(basis.init(bytes.data(), std::uint32_t(bytes.size())) && basis.start_transcoding(), "header", "is not a valid Basis Universal texture");
        const bool pair = !basis.is_hdr() && settings.usage == Usage::Normal && basis.get_dfd_channel_id0() == basist::KTX2_DF_CHANNEL_ETC1S_RRR &&
                          basis.get_dfd_channel_id1() == basist::KTX2_DF_CHANNEL_ETC1S_GGG;
        const auto as = basis.is_hdr() ? basist::transcoder_texture_format::cTFBC6H : pair ? basist::transcoder_texture_format::cTFBC5_RG : basist::transcoder_texture_format::cTFBC7_RGBA;
        texels = stored(basis.is_hdr() ? 143 : pair ? 141 : 145);
        made.resize(shape.levels);
        afford(settings, "header", double(shape.width) * shape.height * shape.layers * shape.faces * 4 / 3);
        for (std::uint32_t l = 0; l < shape.levels; ++l)
            for (std::uint32_t i = 0; i < shape.layers * shape.faces; ++i) {
                auto& to = made[l].emplace_back();
                to.resize(std::size_t(storedBytes(texels, std::max(1u, shape.width >> l), std::max(1u, shape.height >> l))));
                require(basis.transcode_image_level(l, i / shape.faces, i % shape.faces, to.data(), std::uint32_t(to.size() / 16), as), "levels/" + std::to_string(l), "the texture is damaged");
            }
        auto image = assemble(texels, shape, [&](std::uint32_t l, std::uint32_t layer, std::uint32_t face, std::uint64_t) -> std::string_view { return made[l][layer * shape.faces + face]; }, settings, losses);
        image.sourceFormat = "basis";
        image.alpha = !basis.is_hdr() && basis.get_has_alpha() != 0;
        return image;
    }
    texels = stored(h[0]);
    require(scheme == 0 || scheme == 2 || scheme == 3, "header/supercompressionScheme", "is not known", ErrorCode::Unsupported);
    return assemble(texels, shape, [&](std::uint32_t l, std::uint32_t layer, std::uint32_t face, std::uint64_t size) -> std::string_view {
        const auto where = "levels/" + std::to_string(l);
        const auto& level = levels[l];
        require(level.at <= bytes.size() && level.size <= bytes.size() - level.at, where, "the file ends before the texture does");
        std::string_view all = bytes.substr(std::size_t(level.at), std::size_t(level.size));
        const auto whole = size * shape.layers * shape.faces;
        if (scheme) {
            auto& to = kept[l];
            if (to.empty()) {
                to.resize(std::size_t(whole));
                std::size_t got = 0;
                if (scheme == 2) {
                    got = ZSTD_decompress(to.data(), to.size(), all.data(), all.size());
                    require(!ZSTD_isError(got), where, "the packed texels are damaged");
                } else {
                    require(all.size() <= INT32_MAX && whole <= INT32_MAX, where, "zlib levels are read up to 2 GiB", ErrorCode::OutOfRange);
                    got = std::size_t(std::max(0, stbi_zlib_decode_buffer(to.data(), int(to.size()), all.data(), int(all.size()))));
                }
                require(got == whole, where, "the packed texels are not all there");
            }
            all = to;
        }
        const auto from = size * (std::uint64_t(layer) * shape.faces + face);
        require(from + size <= all.size(), where, "is smaller than its size says");
        return all.substr(std::size_t(from), std::size_t(size));
    }, settings, losses);
}
}
