// DirectDraw surfaces, with and without the header of Direct3D 10.
#include "Container.hpp"
#include <cstring>

namespace haniya::formats {
namespace {
struct Dxgi { std::uint32_t dxgi, vk; };
constexpr Dxgi dxgi[]{{2, 109}, {3, 107}, {4, 108}, {6, 106}, {10, 97}, {11, 91}, {12, 95}, {13, 92}, {14, 96}, {16, 103}, {17, 101}, {18, 102}, {24, 64},
    {26, 122}, {28, 37}, {29, 43}, {30, 41}, {31, 38}, {32, 42}, {34, 83}, {35, 77}, {36, 81}, {37, 78}, {38, 82}, {41, 100}, {42, 98}, {43, 99}, {49, 16},
    {50, 20}, {51, 17}, {52, 21}, {54, 76}, {56, 70}, {57, 74}, {58, 71}, {59, 75}, {61, 9}, {62, 13}, {63, 10}, {64, 14}, {67, 123}, {71, 133}, {72, 134},
    {74, 135}, {75, 136}, {77, 137}, {78, 138}, {80, 139}, {81, 140}, {83, 141}, {84, 142}, {85, 4}, {86, 8}, {87, 44}, {91, 50}, {95, 143}, {96, 144},
    {98, 145}, {99, 146}};
constexpr std::uint32_t name(const char (&s)[5]) { return std::uint32_t(std::uint8_t(s[0])) | std::uint32_t(std::uint8_t(s[1])) << 8 | std::uint32_t(std::uint8_t(s[2])) << 16 | std::uint32_t(std::uint8_t(s[3])) << 24; }
constexpr Dxgi fourCc[]{{name("DXT1"), 133}, {name("DXT2"), 135}, {name("DXT3"), 135}, {name("DXT4"), 137}, {name("DXT5"), 137}, {name("RXGB"), 137}, {name("ATI1"), 139},
    {name("BC4U"), 139}, {name("BC4S"), 140}, {name("ATI2"), 141}, {name("BC5U"), 141}, {name("BC5S"), 142}, {36, 91}, {110, 92}, {111, 76}, {112, 83}, {113, 97},
    {114, 100}, {115, 103}, {116, 109}};
}

Value readDds(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    const auto bytes = source.bytes;
    require(bytes.size() >= 128, "header", "the file ends before its header does");
    std::uint32_t h[37]{};
    std::memcpy(h, bytes.data(), std::min<std::size_t>(sizeof h, bytes.size()));
    require(h[1] == 124 && h[19] == 32, "header", "invalid header");
    Shape shape;
    shape.height = h[3];
    shape.width = h[4];
    shape.levels = h[2] & 0x20000 ? std::max(1u, h[7]) : 1;
    const auto flags = h[20], four = h[21], caps = h[28];
    if (caps & 0x200000) shape.depth = std::max(1u, h[6]);
    if (caps & 0x200) {
        require((caps & 0xFC00) == 0xFC00, "header", "a cube with faces missing is not a texture", ErrorCode::Unsupported);
        shape.faces = 6;
    }
    std::size_t start = 128;
    Stored texels;
    if ((flags & 4) && four == name("DX10")) {
        require(bytes.size() >= 148, "header", "the file ends before its header does");
        start = 148;
        for (const auto& each : dxgi) if (each.dxgi == h[32]) texels = stored(each.vk);
        if (h[32] == 65) texels.bytes = 1, texels.masks[3] = 0xFF;                                         // Alpha alone.
        if (h[32] == 88) texels.bytes = 4, texels.masks[0] = 0xFF0000, texels.masks[1] = 0xFF00, texels.masks[2] = 0xFF;  // One byte unused.
        if (h[32] == 115) texels = stored(8), texels.masks[0] = 0xF00, texels.masks[1] = 0xF0, texels.masks[2] = 0xF, texels.masks[3] = 0xF000;
        require(texels.bytes != 0, "header/dxgiFormat", ("format " + std::to_string(h[32]) + " is not for textures that are shown").c_str(), ErrorCode::Unsupported);
        shape.layers = std::max(1u, h[35]);
        shape.array = shape.layers > 1;
        if (h[34] & 4) shape.faces = 6;
        if (h[33] != 4) shape.depth = 1;
        if (h[33] == 2) shape.height = 1;
    } else if (flags & 4) {
        for (const auto& each : fourCc) if (each.dxgi == four) texels = stored(each.vk);
        require(texels.bytes != 0, "header/fourCC", ("\"" + std::string(bytes.substr(84, 4)) + "\" is not a known format").c_str(), ErrorCode::Unsupported);
        texels.redInAlpha = four == name("RXGB") || (texels.format == 137 && settings.usage == Usage::Normal && (flags & 0x80000000));
        if (four == name("DXT2") || four == name("DXT4")) losses.push_back({"header", "colours are stored multiplied with alpha and stay so"});
    } else {
        texels.bytes = h[22] / 8;
        require(texels.bytes >= 1 && texels.bytes <= 4 && h[22] % 8 == 0, "header", "invalid texel size");
        std::memcpy(texels.masks, h + 23, sizeof texels.masks);
        if (!(flags & 0x20040)) std::memset(texels.masks, 0, 3 * sizeof(std::uint32_t));  // Neither colour nor luminance.
        if (!(flags & 3)) texels.masks[3] = 0;
        texels.gray = (flags & 0x20000) != 0;
        require((texels.masks[0] | texels.masks[1] | texels.masks[2] | texels.masks[3]) != 0, "header", "palettes and other old texels are not read; save as DXT or DX10", ErrorCode::Unsupported);
        if (texels.bytes == 4 && texels.masks[0] == 0xFF && texels.masks[1] == 0xFF00 && texels.masks[2] == 0xFF0000 && texels.masks[3] == 0xFF000000u) texels = stored(37);
    }
    // One face or layer after another, each from its largest level to its smallest.
    std::uint64_t whole = 0;
    for (std::uint32_t l = 0; l < shape.levels && l < 32; ++l)
        whole += storedBytes(texels, std::max(1u, shape.width >> l), std::max(1u, shape.height >> l)) * std::max(1u, shape.depth >> l);
    return assemble(texels, shape, [&](std::uint32_t level, std::uint32_t layer, std::uint32_t face, std::uint64_t size) {
        std::uint64_t at = start + whole * (std::uint64_t(layer) * shape.faces + face);
        for (std::uint32_t l = 0; l < level; ++l)
            at += storedBytes(texels, std::max(1u, shape.width >> l), std::max(1u, shape.height >> l)) * std::max(1u, shape.depth >> l);
        require(at <= bytes.size() && size <= bytes.size() - at, "levels/" + std::to_string(level), "the file ends before the texture does");
        return bytes.substr(std::size_t(at), std::size_t(size));
    }, settings, losses);
}

constexpr Reader all[]{{"dds", readDds}, {"ktx", readKtx}, {"ktx2", readKtx2}, {"compress", compress}, {"uncompress", uncompress}};
const std::span<const Reader> readers = all;
}
