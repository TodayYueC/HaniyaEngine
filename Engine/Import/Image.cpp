// PNG, JPEG, BMP, TGA, GIF (first frame) and Radiance HDR through stb_image. 8-bit files stay
// RGBA8; 16-bit and HDR files become linear float textures and keep their precision.
#include "ImageParts.hpp"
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

// Counts image descriptors without decoding them. The data of each must be all there.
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
        require(pos <= b.size(), "frames/" + std::to_string(frames), "the file ends before its frames do");
    }
    return frames;
}

// The Exif orientation of a JPEG, or 1.
int orientation(std::string_view b) {
    const auto u8 = [&](std::size_t i) { return i < b.size() ? std::uint32_t(static_cast<unsigned char>(b[i])) : 0u; };
    const auto big = [&](std::size_t i) { return u8(i) << 8 | u8(i + 1); };
    for (std::size_t at = 2; u8(at) == 0xFF && u8(at + 1) != 0xDA && at < b.size(); at += 2 + big(at + 2)) {
        if (u8(at + 1) != 0xE1 || b.substr(at + 4, 6) != std::string_view("Exif\0\0", 6)) continue;
        const auto tiff = at + 10;
        const bool little = u8(tiff) == 'I';
        const auto u16 = [&](std::size_t i) { return little ? u8(i) | u8(i + 1) << 8 : big(i); };
        const auto u32 = [&](std::size_t i) { return little ? u16(i) | u16(i + 2) << 16 : u16(i) << 16 | u16(i + 2); };
        const auto table = tiff + u32(tiff + 4);
        for (std::uint32_t i = 0, n = u16(table); i < n; ++i)
            if (const auto entry = table + 2 + std::size_t(i) * 12; u16(entry) == 0x0112) return int(u16(entry + 8));
    }
    return 1;
}

struct FreeInts { void operator()(int* p) const { stbi_image_free(p); } };
void readGif(ImageAsset& image, std::string_view bytes, std::size_t frames, const Settings& settings, std::vector<Loss>& losses) {
    auto& t = image.texture;
    if (double(t.width) * t.height * 4 * double(frames) > INT32_MAX) fail(ErrorCode::OutOfRange, "frames", "the frames need more than the 2 GiB the decoder can address");
    afford(settings, "frames", double(t.width) * t.height * 4 * double(frames));
    int w = 0, h = 0, layers = 0, channels = 0;
    int* raw = nullptr;
    const Pixels<stbi_uc> pixels(stbi_load_gif_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), int(bytes.size()), &raw, &w, &h, &layers, &channels, 4), stbi_image_free);
    const std::unique_ptr<int, FreeInts> delays(raw);
    if (!pixels || std::size_t(layers) != frames) fail(ErrorCode::Corrupt, "pixels", "the file ends before its frames do");
    std::vector<float> seconds;
    for (int i = 0; i < layers; ++i) seconds.push_back(raw[i] > 10 ? float(raw[i]) / 1000 : .1f);  // As browsers show frames with no usable time.
    storeFrames(image, pixels.get(), seconds, settings, losses);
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
        storeFloat(image, {pixels.get(), pixels.get() + count}, false);
    } else if (deep) {
        const auto pixels = decoded(stbi_load_16_from_callbacks(&callbacks, &reader, &w, &h, &channels, 4), reader);
        store16(image, pixels.get());
    } else if (const auto frames = format == "gif" ? gifFrames(bytes) : 1; frames > 1) {
        readGif(image, bytes, frames, settings, losses);
    } else {
        const auto pixels = decoded(stbi_load_from_callbacks(&callbacks, &reader, &w, &h, &channels, 4), reader);
        store8(image, {pixels.get(), pixels.get() + count});
        if (format == "jpeg") turn(t, orientation(bytes));
    }
    return image;
}
}
