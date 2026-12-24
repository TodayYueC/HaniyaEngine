// What texels in a file become: a format of the engine as it is, or the nearest one that holds every value.
#include "Container.hpp"
#include <haniya/render/Names.hpp>
#include <algorithm>
#include <atomic>
#include <basisu_transcoder.h>
#include <basisu_astc_helpers.h>
#include <bcdec.h>
#include <bit>
#include <cmath>
#include <cstring>
#include <etcdec.h>

namespace haniya::formats {
namespace {
using F = render::PixelFormat;
struct Direct { std::uint32_t vk; F format; };
constexpr Direct direct[]{
    {9, F::R8}, {13, F::R8UI}, {14, F::R8I}, {15, F::R8}, {16, F::RG8}, {20, F::RG8UI}, {21, F::RG8I}, {22, F::RG8}, {37, F::RGBA8}, {41, F::RGBA8UI},
    {42, F::RGBA8I}, {43, F::RGBA8}, {51, F::RGBA8}, {57, F::RGBA8}, {64, F::RGB10A2}, {70, F::R16}, {74, F::R16UI}, {75, F::R16I}, {76, F::R16F}, {77, F::RG16},
    {81, F::RG16UI}, {82, F::RG16I}, {83, F::RG16F}, {91, F::RGBA16}, {95, F::RGBA16UI}, {96, F::RGBA16I}, {97, F::RGBA16F}, {98, F::R32UI},
    {99, F::R32I}, {100, F::R32F}, {101, F::RG32UI}, {102, F::RG32I}, {103, F::RG32F}, {107, F::RGBA32UI}, {108, F::RGBA32I}, {109, F::RGBA32F},
    {122, F::RG11B10F}, {131, F::BC1}, {132, F::BC1}, {133, F::BC1}, {134, F::BC1}, {135, F::BC2}, {136, F::BC2}, {137, F::BC3}, {138, F::BC3},
    {139, F::BC4}, {140, F::BC4S}, {141, F::BC5}, {142, F::BC5S}, {143, F::BC6H}, {144, F::BC6HS}, {145, F::BC7}, {146, F::BC7}};
std::optional<F> directly(std::uint32_t vk) {
    for (const auto& d : direct) if (d.vk == vk) return d.format;
    return {};
}

// Texels of several bytes that the engine has no format for, one channel after another.
struct Plain { std::uint32_t vk; std::uint8_t channels, size; char kind; bool swapped; };  // u: 0..1, s: -1..1, f: float.
constexpr Plain plain[]{{10, 1, 1, 's', false}, {17, 2, 1, 's', false}, {23, 3, 1, 'u', false}, {24, 3, 1, 's', false}, {29, 3, 1, 'u', false},
    {30, 3, 1, 'u', true}, {36, 3, 1, 'u', true}, {38, 4, 1, 's', false}, {44, 4, 1, 'u', true}, {50, 4, 1, 'u', true}, {52, 4, 1, 's', false},
    {71, 1, 2, 's', false}, {78, 2, 2, 's', false}, {84, 3, 2, 'u', false}, {85, 3, 2, 's', false}, {90, 3, 2, 'f', false}, {92, 4, 2, 's', false}, {106, 3, 4, 'f', false}};
const Plain* plainly(std::uint32_t vk) {
    for (const auto& p : plain) if (p.vk == vk) return &p;
    return nullptr;
}
struct Packed { std::uint32_t vk, bytes, masks[4]; };
constexpr Packed packed[]{{2, 2, {0xF000, 0xF00, 0xF0, 0xF}}, {3, 2, {0xF0, 0xF00, 0xF000, 0xF}}, {4, 2, {0xF800, 0x7E0, 0x1F, 0}}, {5, 2, {0x1F, 0x7E0, 0xF800, 0}},
    {6, 2, {0xF800, 0x7C0, 0x3E, 1}}, {7, 2, {0x3E, 0x7C0, 0xF800, 1}}, {8, 2, {0x7C00, 0x3E0, 0x1F, 0x8000}}, {58, 4, {0x3FF00000, 0xFFC00, 0x3FF, 0xC0000000}}};

constexpr std::uint8_t astcSizes[14][2]{{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {8, 5}, {8, 6}, {8, 8}, {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12}};
int astc(std::uint32_t vk) { return vk >= 157 && vk <= 184 ? int(vk - 157) / 2 : vk >= 1000066000 && vk <= 1000066013 ? int(vk - 1000066000) : -1; }
bool astcHdr(std::uint32_t vk) { return vk >= 1000066000; }

template<class T> T load(const std::uint8_t* p) { T v; std::memcpy(&v, p, sizeof v); return v; }

// What a stored format is turned into. `encoded` normal maps have 0..1 where the file has -1..1.
F target(const Stored& s, Usage usage) {
    if (const auto same = directly(s.format)) {
        if (s.redInAlpha) return F::RGBA8;
        if (usage == Usage::Normal && *same == F::BC4S) return F::BC4;
        if (usage == Usage::Normal && *same == F::BC5S) return F::BC5;
        return *same;
    }
    if (const auto* p = plainly(s.format)) {
        if (p->kind == 'f') return p->size == 2 ? F::RGBA16F : F::RGBA32F;
        if (p->kind == 's' && usage == Usage::Normal) return p->size == 1 ? F::RGBA8 : F::RGBA16;
        return p->kind == 'u' ? p->size == 1 ? F::RGBA8 : F::RGBA16 : p->size == 1 ? F::RGBA16F : F::RGBA32F;
    }
    if (s.format == 123) return F::RGBA16F;  // Shared exponents.
    if (s.format >= 153 && s.format <= 156) return s.format < 155 ? F::R16F : F::RG16F;
    if (astcHdr(s.format)) return F::RGBA16F;
    if (!s.format || s.format == 58) for (const auto mask : s.masks) if (std::popcount(mask) > 8) return F::RGBA16;
    return F::RGBA8;
}

void decodeBlock(const Stored& s, const std::uint8_t* from, std::uint8_t* to, bool srgb) {  // Rows of blockWidth texels.
    const auto vk = s.format;
    if (const int size = astc(vk); size >= 0) {
        basist::color32* const colours = reinterpret_cast<basist::color32*>(to);
        astc_helpers::log_astc_block block;
        const auto mode = astcHdr(vk) ? astc_helpers::cDecodeModeHDR16 : srgb ? astc_helpers::cDecodeModeSRGB8 : astc_helpers::cDecodeModeLDR8;
        if (!astc_helpers::unpack_block(from, block, s.blockWidth, s.blockHeight, false) || !astc_helpers::decode_block(block, colours, s.blockWidth, s.blockHeight, mode))
            fail(ErrorCode::Corrupt, "pixels", "an ASTC block is not valid for this format");
        return;
    }
    const bool wide = vk == 153 || vk == 154, two = vk == 155 || vk == 156;
    if (vk == 147 || vk == 148) etcdec_etc_rgb(from, to, 16);
    else if (vk == 149 || vk == 150) etcdec_etc_rgb_a1(from, to, 16);
    else if (vk == 151 || vk == 152) etcdec_eac_rgba(from, to, 16);
    else if (wide || two) {
        float values[32];
        if (wide) etcdec_eac_r11_float(from, values, 16, vk == 154);
        else etcdec_eac_rg11_float(from, values, 32, vk == 156);
        for (int i = 0; i < (two ? 32 : 16); ++i) {
            const auto half = render::toHalf(values[i]);
            std::memcpy(to + i * 2, &half, 2);
        }
    }
}

// One picture without compression.
void convertTexels(const Stored& s, F as, Usage usage, const std::uint8_t* from, std::uint8_t* to, std::size_t count) {
    const auto* p = plainly(s.format);
    const auto put = [&](const float (&v)[4]) {
        for (const float each : v) {
            if (as == F::RGBA8) *to++ = std::uint8_t(std::lround(std::clamp(each, 0.f, 1.f) * 255));
            else if (as == F::RGBA32F) std::memcpy(to, &each, 4), to += 4;
            else {
                const auto word = as == F::RGBA16 ? std::uint16_t(std::lround(std::clamp(each, 0.f, 1.f) * 65535)) : render::toHalf(each);
                std::memcpy(to, &word, 2);
                to += 2;
            }
        }
    };
    for (std::size_t i = 0; i < count; ++i, from += s.bytes) {
        float v[4]{0, 0, 0, 1};
        if (p) {
            for (std::uint32_t c = 0; c < p->channels; ++c) {
                const auto* at = from + std::size_t(c) * p->size;
                float each = p->kind == 'f' ? p->size == 2 ? render::fromHalf(load<std::uint16_t>(at)) : load<float>(at)
                           : p->kind == 'u' ? p->size == 1 ? float(*at) / 255 : float(load<std::uint16_t>(at)) / 65535
                           : std::max(-1.f, p->size == 1 ? float(std::int8_t(*at)) / 127 : float(load<std::int16_t>(at)) / 32767);
                if (p->kind == 's' && usage == Usage::Normal) each = each / 2 + .5f;
                v[p->swapped && c < 3 ? 2 - c : c] = each;
            }
        } else if (s.format == 123) {
            const auto word = load<std::uint32_t>(from);
            const float scale = std::ldexp(1.f, int(word >> 27) - 24);
            for (int c = 0; c < 3; ++c) v[c] = float(word >> (9 * c) & 511) * scale;
        } else {
            std::uint32_t word = 0;
            std::memcpy(&word, from, s.bytes);
            const auto part = [&](std::uint32_t mask) { return mask ? float(double((word & mask) >> std::countr_zero(mask)) / double(mask >> std::countr_zero(mask))) : 0.f; };
            for (int c = 0; c < 3; ++c) v[c] = part(s.masks[s.gray ? 0 : c]);
            if (s.masks[3]) v[3] = part(s.masks[3]);
        }
        put(v);
    }
}

std::vector<std::uint8_t> convert(const Stored& s, F as, Usage usage, const std::uint8_t* from, std::uint32_t width, std::uint32_t height) {
    const auto size = std::size_t(render::imageBytes(as, width, height));
    std::vector<std::uint8_t> out;
    if (const auto same = directly(s.format)) {
        if (s.redInAlpha) {
            render::TextureData t;
            t.format = *same, t.width = width, t.height = height;
            t.pixels.assign(from, from + render::imageBytes(*same, width, height));
            out = std::move(uncompressed(t).pixels);
            for (std::size_t i = 0; i < out.size(); i += 4) out[i] = out[i + 3], out[i + 3] = 255;
            return out;
        }
        out.assign(from, from + size);
        // Signed ends of a ramp become unsigned ones in the same order, and what lies between follows.
        if (as != *same)
            for (std::size_t i = 0; i < size; i += 8)
                for (int k = 0; k < 2; ++k) out[i + k] = std::uint8_t(std::lround((std::max(-127, int(std::int8_t(out[i + k]))) + 127) * 255 / 254.0));
        return out;
    }
    out.resize(size);
    if (s.blockWidth == 1) {
        const std::size_t row = std::size_t(width) * s.bytes, made = size / height;
        parallel(height, [&](std::size_t y) { convertTexels(s, as, usage, from + y * row, &out[y * made], width); });
        return out;
    }
    const std::size_t texel = render::bytesPerTexel(as), across = (width + s.blockWidth - 1) / s.blockWidth, down = (height + s.blockHeight - 1) / s.blockHeight;
    std::atomic<bool> damaged = false;
    parallel(down, [&](std::size_t by) {
        std::uint8_t block[144 * 8];
        for (std::size_t bx = 0; bx < across && !damaged; ++bx) {
            try {
                decodeBlock(s, from + (by * across + bx) * s.bytes, block, usage == Usage::Color);
            } catch (const Error&) {
                damaged = true;
            }
            for (std::size_t y = 0; y < s.blockHeight && by * s.blockHeight + y < height; ++y)
                std::memcpy(&out[((by * s.blockHeight + y) * width + bx * s.blockWidth) * texel], &block[y * s.blockWidth * texel],
                            std::min<std::size_t>(s.blockWidth, width - bx * s.blockWidth) * texel);
        }
    });
    require(!damaged, "pixels", "a compressed block is not valid for this format");
    return out;
}

void flip(std::vector<std::uint8_t>& pixels, std::size_t rows) {
    const auto row = pixels.size() / rows;
    for (std::size_t y = 0; y < rows / 2; ++y) std::swap_ranges(&pixels[y * row], &pixels[y * row] + row, &pixels[(rows - 1 - y) * row]);
}

bool transparent(const render::TextureData& t) {
    if (render::channels(t.format) != 4 || render::traits(t.format).integer() || render::traits(t.format).packed) return false;
    render::TextureData top = t;
    top.mipPixels.clear();
    if (render::traits(t.format).compressed()) top = uncompressed(top);
    const auto size = render::bytesPerTexel(top.format);
    for (std::size_t i = 0; i < top.pixels.size(); i += size) {
        const auto* p = &top.pixels[i];
        if (size == 4 ? p[3] != 255 : size == 16 ? load<float>(p + 12) < 1 : top.format == F::RGBA16 ? load<std::uint16_t>(p + 6) != 65535 : render::fromHalf(load<std::uint16_t>(p + 6)) < 1) return true;
    }
    return false;
}
}

Stored stored(std::uint32_t vk) {
    Stored out;
    out.format = vk;
    if (const auto same = directly(vk)) {
        const auto t = render::traits(*same);
        out.blockWidth = out.blockHeight = t.block;
        out.bytes = t.bytes;
    } else if (const auto* p = plainly(vk)) {
        out.bytes = std::uint32_t(p->channels) * p->size;
    } else if (vk == 123) {
        out.bytes = 4;
    } else if (vk >= 147 && vk <= 156) {
        out.blockWidth = out.blockHeight = 4;
        out.bytes = vk <= 150 || vk == 153 || vk == 154 ? 8 : 16;
    } else if (const int size = astc(vk); size >= 0) {
        out.blockWidth = astcSizes[size][0];
        out.blockHeight = astcSizes[size][1];
        out.bytes = 16;
    } else {
        for (const auto& each : packed)
            if (each.vk == vk) {
                out.bytes = each.bytes;
                std::copy(std::begin(each.masks), std::end(each.masks), out.masks);
            }
    }
    if (!out.bytes) fail(ErrorCode::Unsupported, "header/format", "texel format " + std::to_string(vk) + " (as VkFormat numbers them) is not for textures that are shown");
    return out;
}

std::uint64_t storedBytes(const Stored& s, std::uint32_t w, std::uint32_t h) {
    return ((std::uint64_t(w) + s.blockWidth - 1) / s.blockWidth) * ((std::uint64_t(h) + s.blockHeight - 1) / s.blockHeight) * s.bytes;
}

ImageAsset assemble(const Stored& s, const Shape& shape, const Picture& at, const Settings& settings, std::vector<Loss>& losses) {
    static const bool ready = (basist::basisu_transcoder_init(), true);  // Tables that ASTC blocks need.
    (void)ready;
    require(shape.width && shape.height && shape.depth && shape.layers && (shape.faces == 1 || shape.faces == 6), "header", "invalid size");
    require(shape.levels <= std::uint32_t(std::bit_width(std::max({shape.width, shape.height, shape.depth}))), "header/levels", "more levels than the size has");
    require(shape.faces == 1 || shape.width == shape.height, "header", "the faces of a cube must be square");
    require(shape.depth == 1 || shape.layers * shape.faces == 1, "header", "an array of volumes is not a texture", ErrorCode::Unsupported);
    ImageAsset image;
    const auto as = target(s, settings.usage);
    const auto layers = std::uint64_t(shape.layers) * shape.faces, slices = std::uint64_t(shape.depth);
    require(layers <= 65536 && slices <= 65536, "header", "too many layers");
    sized(image, settings, shape.width, shape.height, double(render::imageBytes(as, 4, 4)) / 16 * double(layers * slices) * (shape.levels > 1 ? 4.0 / 3 : 1));
    auto& t = image.texture;
    t.format = as;
    t.layers = std::uint32_t(layers * slices);
    t.dimension = shape.depth > 1 ? render::TextureDimension::Tex3D : shape.faces == 6 && shape.layers == 1 ? render::TextureDimension::Cube
                : shape.array || layers > 1 ? render::TextureDimension::Tex2DArray : render::TextureDimension::Tex2D;
    if (shape.faces == 6 && shape.layers > 1) losses.push_back({"header", "an array of cubes becomes an array of its faces"});
    const auto kind = render::traits(as);
    bool unpack = shape.upsideDown && kind.compressed();
    if (kind.integer()) t.filter = render::Filter::Nearest;
    for (std::uint32_t layer = 0; layer < layers; ++layer)
        for (std::uint32_t level = 0; level < shape.levels; ++level) {
            const auto w = std::max(1u, shape.width >> level), h = std::max(1u, shape.height >> level), d = std::max(1u, shape.depth >> level);
            const auto each = storedBytes(s, w, h);
            const auto bytes = at(level, layer / shape.faces, layer % shape.faces, each * d);
            for (std::uint32_t z = 0; z < d; ++z) {
                auto made = convert(s, as, settings.usage, reinterpret_cast<const std::uint8_t*>(bytes.data()) + each * z, w, h);
                if (shape.upsideDown && !unpack) flip(made, h);
                auto& into = level ? t.mipPixels : t.pixels;
                into.insert(into.end(), made.begin(), made.end());
            }
        }
    if (unpack) {
        // Blocks cannot be turned without a loss, their texels can.
        t = uncompressed(t);
        t.mipPixels.clear();
        const auto one = t.pixels.size() / t.layers;
        for (std::uint32_t i = 0; i < t.layers; ++i) {
            std::vector<std::uint8_t> part(t.pixels.begin() + std::ptrdiff_t(one * i), t.pixels.begin() + std::ptrdiff_t(one * (i + 1)));
            flip(part, t.height);
            std::copy(part.begin(), part.end(), t.pixels.begin() + std::ptrdiff_t(one * i));
        }
        losses.push_back({"header/orientation", "the picture is stored upside down, so it is uncompressed to be turned; { compress } packs it again"});
    }
    t.srgb = settings.usage == Usage::Color && render::supportsSrgb(t);
    if (render::expandsR8(t)) t.mipPixels.clear();  // They are made again.
    image.alpha = transparent(t);
    image.sourceChannels = std::uint32_t(kind.channels);
    image.bitDepth = kind.compressed() || kind.packed ? 0 : std::uint32_t(kind.bytes * 8 / kind.channels);
    image.sourceFormat = "vk" + std::to_string(s.format);
    for (const auto& [name, value] : render::names<F>()) if (directly(s.format) == value) image.sourceFormat = name;
    if (const int size = astc(s.format); size >= 0) image.sourceFormat = "astc" + std::to_string(astcSizes[size][0]) + "x" + std::to_string(astcSizes[size][1]);
    else if (s.format >= 147 && s.format <= 152) image.sourceFormat = "etc2";
    else if (s.format >= 153 && s.format <= 156) image.sourceFormat = "eac";
    else if (const auto* p = plainly(s.format)) image.sourceFormat = std::string(p->channels == 1 ? "r" : p->channels == 2 ? "rg" : p->channels == 3 ? "rgb" : "rgba") + std::to_string(p->size * 8) + (p->kind == 's' ? "s" : p->kind == 'f' ? "f" : "");
    else if (s.format == 123) image.sourceFormat = "rgb9e5";
    else if (!directly(s.format)) image.sourceFormat = "packed" + std::to_string(s.bytes * 8);
    return image;
}
}
