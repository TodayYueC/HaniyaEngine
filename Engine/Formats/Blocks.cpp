// Block compression in both directions: BC1 to BC7 to texels and back, for every level, layer and slice.
#include "Container.hpp"
#include <haniya/render/Names.hpp>
#include <algorithm>
#include <atomic>
#include <basisu_transcoder.h>
#include <basisu_astc_hdr_core.h>
#include <bc7enc.h>
#include <bcdec.h>
#include <cmath>
#include <cstring>
#include <haniya/content/Codec.hpp>
#include <haniya/render/Mipmaps.hpp>
#include <mutex>
#include <rgbcx.h>
#include <thread>

namespace haniya::formats {
using F = render::PixelFormat;

void parallel(std::size_t count, const std::function<void(std::size_t)>& each) {
    std::atomic<std::size_t> next = 0;
    const auto work = [&] { for (std::size_t i; (i = next++) < count;) each(i); };
    std::vector<std::thread> helpers;
    for (std::size_t i = 1; i < std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), count); ++i) helpers.emplace_back(work);
    work();
    for (auto& helper : helpers) helper.join();
}

namespace {
// Every picture of a texture in the order it is stored in, with its size and where it is.
template<class Each> void pictures(const render::TextureData& t, std::uint32_t levels, Each&& each) {
    const bool volume = t.dimension == render::TextureDimension::Tex3D;
    for (std::uint32_t i = 0; i < t.layers; ++i) each(t.width, t.height, false);
    for (std::uint32_t layer = 0; layer < (volume ? 1 : t.layers); ++layer)
        for (std::uint32_t level = 1; level <= levels; ++level)
            for (std::uint32_t z = 0; z < (volume ? std::max(1u, t.layers >> level) : 1); ++z)
                each(std::max(1u, t.width >> level), std::max(1u, t.height >> level), true);
}

template<class Convert> render::TextureData converted(const render::TextureData& t, F as, Convert&& convert) {
    auto out = t;
    out.format = as;
    out.pixels.clear();
    out.mipPixels.clear();
    const auto levels = render::preparedLevels(t);
    std::size_t at[2]{};
    pictures(t, levels, [&](std::uint32_t w, std::uint32_t h, bool smaller) {
        const auto& from = smaller ? t.mipPixels : t.pixels;
        auto& to = smaller ? out.mipPixels : out.pixels;
        const auto place = to.size();
        to.resize(place + std::size_t(render::imageBytes(as, w, h)));
        convert(&from[at[smaller]], &to[place], w, h);
        at[smaller] += std::size_t(render::imageBytes(t.format, w, h));
    });
    return out;
}

F texelsOf(F f) {
    switch (f) {
    case F::BC1: case F::BC2: case F::BC3: case F::BC7: return F::RGBA8;
    case F::BC4: return F::R8;
    case F::BC5: return F::RG8;
    case F::BC4S: return F::R32F;
    case F::BC5S: return F::RG32F;
    default: return F::RGBA16F;
    }
}

void unpack(F f, const std::uint8_t* from, std::uint8_t* to) {  // 16 texels in rows of 4.
    switch (f) {
    case F::BC1: bcdec_bc1(from, to, 16); break;
    case F::BC2: bcdec_bc2(from, to, 16); break;
    case F::BC3: bcdec_bc3(from, to, 16); break;
    case F::BC7: bcdec_bc7(from, to, 16); break;
    case F::BC4: bcdec_bc4(from, to, 4, 0); break;
    case F::BC5: bcdec_bc5(from, to, 8, 0); break;
    case F::BC4S: bcdec_bc4_float(from, to, 4, 1); break;
    case F::BC5S: bcdec_bc5_float(from, to, 8, 1); break;
    default: {
        std::uint16_t rgb[48];
        bcdec_bc6h_half(from, rgb, 12, f == F::BC6HS);
        for (int i = 0; i < 16; ++i) {
            std::memcpy(to + i * 8, &rgb[i * 3], 6);
            const std::uint16_t one = 0x3C00;
            std::memcpy(to + i * 8 + 6, &one, 2);
        }
    }
    }
}

using Texels = float[16][4];
void pack(F f, bool colour, const Texels& texels, std::uint8_t* to) {
    if (f == F::BC6H) {
        basist::half_float rgb[48];
        for (int i = 0; i < 16; ++i)
            for (int c = 0; c < 3; ++c) rgb[i * 3 + c] = basist::half_float(render::toHalf(std::clamp(texels[i][c], 0.f, 65504.f)));
        basist::astc_6x6_hdr::fast_bc6h_params params;
        params.m_num_diff_endpoint_modes_to_try = basist::astc_6x6_hdr::BC6H_NUM_DIFF_ENDPOINT_MODES_TO_TRY_9;
        params.m_max_2subset_pats_to_try = 4;
        basist::bc6h_block block;
        basist::astc_6x6_hdr::fast_encode_bc6h(rgb, &block, params);
        std::memcpy(to, &block, sizeof block);
        return;
    }
    std::uint8_t rgba[64];
    for (int i = 0; i < 16; ++i)
        for (int c = 0; c < 4; ++c) rgba[i * 4 + c] = std::uint8_t(std::lround(std::clamp(texels[i][c], 0.f, 1.f) * 255));
    if (f == F::BC1) {
        for (int i = 0; i < 16; ++i) if (rgba[i * 4 + 3] < 128) {
            // Texels that are not there need the mode with three colours, in which this encoder takes no hint of where
            // they are. So their selectors are written over a block of the rest.
            std::uint8_t opaque[64];
            int known = -1;
            for (int k = 0; k < 16; ++k) if (rgba[k * 4 + 3] >= 128) known = k;
            if (known < 0) {
                const std::uint8_t none[8]{0, 0, 0, 0, 255, 255, 255, 255};
                std::memcpy(to, none, 8);
                return;
            }
            for (int k = 0; k < 16; ++k) std::memcpy(opaque + k * 4, rgba + (rgba[k * 4 + 3] >= 128 ? k : known) * 4, 4);
            rgbcx::encode_bc1(rgbcx::MAX_LEVEL, to, opaque, true, false);
            std::uint16_t ends[2];
            std::uint32_t selectors;
            std::memcpy(ends, to, 4);
            std::memcpy(&selectors, to + 4, 4);
            if (ends[0] > ends[1]) {  // Four colours: 0, 1, 2/3 and 1/3 become 0, 1 and a half.
                std::swap(ends[0], ends[1]);
                for (int k = 0; k < 16; ++k) {
                    static constexpr std::uint32_t swapped[]{1, 0, 2, 2};
                    const auto old = selectors >> (2 * k) & 3;
                    selectors = (selectors & ~(3u << (2 * k))) | swapped[old] << (2 * k);
                }
            }
            for (int k = 0; k < 16; ++k) if (rgba[k * 4 + 3] < 128) selectors |= 3u << (2 * k);
            std::memcpy(to, ends, 4);
            std::memcpy(to + 4, &selectors, 4);
            return;
        }
        rgbcx::encode_bc1(rgbcx::MAX_LEVEL, to, rgba, false, false);
    } else if (f == F::BC3) rgbcx::encode_bc3_hq(rgbcx::MAX_LEVEL, to, rgba);
    else if (f == F::BC4) rgbcx::encode_bc4(to, rgba);
    else if (f == F::BC5) rgbcx::encode_bc5_hq(to, rgba);
    else {
        bc7enc_compress_block_params params;
        bc7enc_compress_block_params_init(&params);
        if (!colour) bc7enc_compress_block_params_init_linear_weights(&params);
        params.m_uber_level = 1;
        bc7enc_compress_block(to, rgba, &params);
    }
}

void prepareEncoders() {
    static std::once_flag once;
    std::call_once(once, [] {
        rgbcx::init();
        bc7enc_compress_block_init();
        basist::bc6h_enc_init();
        basist::basisu_transcoder_init();
    });
}

F wanted(const ImageAsset& image, std::string_view name) {
    const auto& t = image.texture;
    const auto kind = render::traits(t.format);
    if (name == "auto") {
        if (kind.values == render::PixelValues::Float) return F::BC6H;
        if (image.usage == Usage::Normal) return F::BC5;
        return kind.channels == 1 && !t.srgb ? F::BC4 : kind.channels == 2 ? F::BC5 : F::BC7;
    }
    for (const auto f : {F::BC1, F::BC3, F::BC4, F::BC5, F::BC6H, F::BC7})
        for (const auto& [known, value] : render::names<F>()) if (value == f && known == name) return f;
    fail(ErrorCode::InvalidValue, "compress", "unknown format \"" + std::string(name) + "\"");
}
}

render::TextureData uncompressed(const render::TextureData& t) {
    if (!render::traits(t.format).compressed()) return t;
    const auto as = texelsOf(t.format);
    const std::size_t texel = render::bytesPerTexel(as), size = render::traits(t.format).bytes;
    return converted(t, as, [&](const std::uint8_t* from, std::uint8_t* to, std::uint32_t w, std::uint32_t h) {
        const std::size_t across = (w + 3) / 4;
        parallel((h + 3) / 4, [&](std::size_t by) {
            alignas(16) std::uint8_t block[16 * 16];
            for (std::size_t bx = 0; bx < across; ++bx) {
                unpack(t.format, from + (by * across + bx) * size, block);
                for (std::size_t y = by * 4; y < std::min<std::size_t>(h, by * 4 + 4); ++y)
                    std::memcpy(to + (y * w + bx * 4) * texel, block + (y % 4) * 4 * texel, std::min<std::size_t>(4, w - bx * 4) * texel);
            }
        });
    });
}

Value uncompress(const Source& source, const Settings&, std::vector<Loss>&) {
    auto image = std::get<ImageAsset>(take(content::decodeValue({reinterpret_cast<const std::uint8_t*>(source.bytes.data()), source.bytes.size()}, {})));
    image.texture = uncompressed(image.texture);
    return image;
}

namespace {
// One texel of anything that can be compressed.
void texel(const render::TextureData& t, const std::uint8_t* p, float (&out)[4]) {
    const auto kind = render::traits(t.format);
    const std::size_t channels = kind.channels, size = kind.bytes / channels;
    out[0] = out[1] = out[2] = 0, out[3] = 1;
    for (std::size_t c = 0; c < channels; ++c) {
        const auto* at = p + c * size;
        std::uint16_t word = 0;
        if (size == 1) out[c] = float(*at) / 255;
        else if (size == 4) std::memcpy(&out[c], at, 4);
        else std::memcpy(&word, at, 2), out[c] = kind.values == render::PixelValues::Unorm ? float(word) / 65535 : render::fromHalf(word);
    }
}

void packed(ImageAsset& image, F as) {
    auto& t = image.texture;
    const bool colour = t.srgb;
    if (render::expandsR8(t)) {  // One channel shows as gray.
        std::vector<std::uint8_t> gray(t.pixels.size() * 4, 255);
        for (std::size_t i = 0; i < t.pixels.size(); ++i) gray[i * 4] = gray[i * 4 + 1] = gray[i * 4 + 2] = t.pixels[i];
        t.pixels = std::move(gray);
        t.format = F::RGBA8;
    }
    if (auto error = render::prepareMipmaps(t)) throw *error;
    const std::size_t size = render::bytesPerTexel(t.format), block = render::traits(as).bytes;
    t = converted(t, as, [&](const std::uint8_t* from, std::uint8_t* to, std::uint32_t w, std::uint32_t h) {
        const std::size_t across = (w + 3) / 4;
        parallel((h + 3) / 4, [&](std::size_t by) {
            for (std::size_t bx = 0; bx < across; ++bx) {
                Texels texels;
                for (std::size_t i = 0; i < 16; ++i)  // The last texels of the picture fill a block that reaches past it.
                    texel(t, from + (std::min<std::size_t>(by * 4 + i / 4, h - 1) * w + std::min<std::size_t>(bx * 4 + i % 4, w - 1)) * size, texels[i]);
                pack(as, colour, texels, to + (by * across + bx) * block);
            }
        });
    });
    t.mipmaps.reset();
    image.bitDepth = 0;
}
}

Value compress(const Source& source, const Settings&, std::vector<Loss>& losses) {
    prepareEncoders();
    auto image = std::get<ImageAsset>(take(content::decodeValue({reinterpret_cast<const std::uint8_t*>(source.bytes.data()), source.bytes.size()}, {})));
    auto& t = image.texture;
    const bool automatic = source.path == "auto";
    const auto kind = render::traits(t.format);
    if (kind.integer() || kind.packed || kind.values == render::PixelValues::Depth) {
        require(automatic, "compress", "there is no compressed format for the texels of this image", ErrorCode::Unsupported);
        return image;
    }
    const auto as = wanted(image, source.path);
    if (kind.compressed()) {
        const bool lacksLevels = t.mipPixels.empty() && t.mipmaps.value_or(t.filter == render::Filter::Linear) && std::max(t.width, t.height) > 1;
        const bool canMake = t.format != F::BC2 && t.format != F::BC4S && t.format != F::BC5S && t.format != F::BC6HS;
        if (automatic ? !lacksLevels || !canMake : t.format == as && !lacksLevels) return image;
        const auto same = t.format;
        t = uncompressed(t);
        packed(image, automatic ? same : as);
        return image;
    }
    if (as == F::BC6H) {
        const std::size_t size = render::bytesPerTexel(t.format);
        bool negative = false;
        for (std::size_t i = 0; i < t.pixels.size() && !negative; i += size) {
            float v[4];
            texel(t, &t.pixels[i], v);
            negative = v[0] < 0 || v[1] < 0 || v[2] < 0;
        }
        if (automatic && (negative || image.alpha)) return image;
        if (negative) losses.push_back({"compress", "bc6h has no negative values; they become 0"});
        if (image.alpha) losses.push_back({"compress", "bc6h has no alpha"});
        image.alpha = false;
    }
    require(!t.srgb || (as != F::BC4 && as != F::BC5), "compress", "bc4 and bc5 hold values, not colours; use bc7 or bc1, or { usage: \"data\" }", ErrorCode::InvalidValue);
    packed(image, as);
    return image;
}
}
