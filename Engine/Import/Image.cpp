// PNG, JPEG, BMP, TGA, GIF (first frame) and Radiance HDR through stb_image. 8-bit files stay
// RGBA8; 16-bit and HDR files become linear float textures and keep their precision.
#include "Readers.hpp"
#include <haniya/render/Half.hpp>
#include <stb_image.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace haniya::importers {
namespace {
// stb_image pads short files with zeros. This reader notices when it is asked for more than there is.
struct Reader {
    std::string_view bytes;
    std::size_t at = 0;
    char* buffer = nullptr;  // stb's own; it is refilled whole, so only an empty refill is short.
    bool short_ = false;

    static int read(void* self, char* data, int size) {
        auto& r = *static_cast<Reader*>(self);
        if (!r.buffer) r.buffer = data;
        const auto n = std::min(std::size_t(size), r.bytes.size() - std::min(r.at, r.bytes.size()));
        if (n) std::memcpy(data, r.bytes.data() + r.at, n);
        r.at += n;
        if (data == r.buffer ? !n : n < std::size_t(size)) r.short_ = true;
        return int(n);
    }
    static void skip(void* self, int n) { static_cast<Reader*>(self)->at += std::size_t(std::int64_t(n)); }
    static int eof(void* self) { return static_cast<Reader*>(self)->at >= static_cast<Reader*>(self)->bytes.size(); }
};
constexpr stbi_io_callbacks callbacks{Reader::read, Reader::skip, Reader::eof};

template<class T> using Pixels = std::unique_ptr<T, decltype(&stbi_image_free)>;
template<class T> Pixels<T> decoded(T* pixels, const Reader& reader) {
    Pixels<T> out(pixels, stbi_image_free);
    if (reader.short_) fail(ErrorCode::Corrupt, "pixels", "the file ends before the image does");
    if (!out) fail(ErrorCode::Corrupt, "pixels", std::string("cannot decode the image: ") + (stbi_failure_reason() ? stbi_failure_reason() : "unknown"));
    return out;
}

// Counts image descriptors without decoding them.
std::size_t gifFrames(std::string_view b) {
    const auto at = [&](std::size_t i) { return i < b.size() ? static_cast<unsigned char>(b[i]) : 0u; };
    const auto palette = [](unsigned flags) { return flags & 0x80 ? std::size_t(3) << ((flags & 7) + 1) : 0; };
    std::size_t pos = 13 + palette(at(10)), frames = 0;
    while (pos < b.size()) {
        const auto block = at(pos);
        if (block == 0x2C) {
            ++frames;
            pos += 11 + palette(at(pos + 9));
        } else if (block == 0x21) {
            pos += 2;
        } else {
            break;
        }
        while (pos < b.size() && at(pos)) pos += at(pos) + 1;  // Data sub-blocks up to an empty one.
        ++pos;
    }
    return frames;
}

float toLinear(float v) { return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f); }

void storeFloat(render::TextureData& t, const float* values, std::size_t count, bool full) {
    t.format = full ? render::PixelFormat::RGBA32F : render::PixelFormat::RGBA16F;
    t.srgb = false;
    t.mipmaps = true;
    t.pixels.resize(count * (full ? 4 : 2));
    if (full) std::memcpy(t.pixels.data(), values, count * 4);
    else for (std::size_t i = 0; i < count; ++i) {
        const auto half = render::toHalf(values[i]);
        std::memcpy(&t.pixels[i * 2], &half, 2);
    }
}
}

ImageAsset readImage(std::string_view bytes, std::string_view format, const Settings& settings, std::vector<Loss>& losses) {
    if (bytes.size() > INT32_MAX) fail(ErrorCode::OutOfRange, "header", "compressed images are read up to 2 GiB");
    int w = 0, h = 0, channels = 0;
    {
        Reader reader{bytes};
        if (!stbi_info_from_callbacks(&callbacks, &reader, &w, &h, &channels) || w < 1 || h < 1)
            fail(ErrorCode::Corrupt, "header", std::string("invalid image header: ") + (stbi_failure_reason() ? stbi_failure_reason() : "no size"));
    }
    const auto side = std::to_string(w) + "x" + std::to_string(h);
    const bool hdr = format == "hdr";
    bool deep = false;
    if (format == "png") {
        Reader reader{bytes};
        deep = stbi_is_16_bit_from_callbacks(&callbacks, &reader) != 0;
    }
    const std::size_t count = std::size_t(w) * std::size_t(h) * 4;
    const std::size_t decodedBytes = count * (hdr ? 4 : deep ? 2 : 1);
    afford(settings, "header", double(count) * (hdr || (deep && settings.usage == Usage::Data) ? 4 : deep ? 2 : 1));
    if (decodedBytes > INT32_MAX) fail(ErrorCode::OutOfRange, "header", side + " needs more than the 2 GiB the decoder can address");

    ImageAsset image;
    image.usage = settings.usage;
    image.bitDepth = deep ? 16 : hdr ? 32 : 8;
    image.sourceChannels = std::uint32_t(channels);
    static constexpr const char* names[] = {"", "gray", "grayAlpha", "rgb", "rgba"};
    image.sourceFormat = names[std::clamp(channels, 0, 4)];
    if (format == "png") {
        const auto type = static_cast<unsigned char>(bytes[25]);
        image.bitDepth = static_cast<unsigned char>(bytes[24]);
        if (type == 3) {
            image.sourceFormat = "palette";
            image.sourceChannels = 1;
        }
    }
    image.sourceFormat = hdr ? "rgbe" : image.sourceFormat + std::to_string(image.bitDepth);
    auto& t = image.texture;
    t.width = std::uint32_t(w);
    t.height = std::uint32_t(h);
    Reader reader{bytes};
    if (hdr) {
        const auto pixels = decoded(stbi_loadf_from_callbacks(&callbacks, &reader, &w, &h, &channels, 4), reader);
        const auto* first = pixels.get();
        storeFloat(t, first, count, std::any_of(first, first + count, [](float v) { return v > 65504.f; }));
    } else if (deep) {
        const auto pixels = decoded(stbi_load_16_from_callbacks(&callbacks, &reader, &w, &h, &channels, 4), reader);
        std::vector<float> values(count);
        for (std::size_t i = 0; i < count; ++i) {
            const float v = float(pixels.get()[i]) / 65535.f;
            const bool alpha = i % 4 == 3;
            values[i] = settings.usage == Usage::Color && !alpha ? toLinear(v) : v;
            image.alpha |= alpha && pixels.get()[i] != 65535;
        }
        // Heights and other measurements need all 16 bits, which half floats do not have.
        storeFloat(t, values.data(), count, settings.usage == Usage::Data);
    } else {
        const auto pixels = decoded(stbi_load_from_callbacks(&callbacks, &reader, &w, &h, &channels, 4), reader);
        t.srgb = settings.usage == Usage::Color;
        t.pixels.assign(pixels.get(), pixels.get() + count);
        for (std::size_t i = 3; i < count && !image.alpha; i += 4) image.alpha = t.pixels[i] != 255;
    }
    if (format == "gif") {
        if (const auto frames = gifFrames(bytes); frames > 1)
            losses.push_back({"frames", "only the first of " + std::to_string(frames) + " frames is used"});
    }
    return image;
}
}
