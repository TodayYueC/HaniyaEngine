// Photoshop files, small (.psd) and large (.psb): the finished picture that the program stores beside the layers.
#include "../Import/ImageParts.hpp"
#include "Module.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace haniya::formats {
namespace {
struct Bytes {  // Big endian, and never past the end.
    std::string_view data;
    std::size_t at = 0;
    std::string_view take(std::uint64_t n, const char* where) {
        require(n <= data.size() - at, where, "the file ends before this does");
        const auto out = data.substr(at, std::size_t(n));
        at += std::size_t(n);
        return out;
    }
    std::uint64_t number(int size, const char* where) {
        std::uint64_t v = 0;
        for (const char c : take(std::uint64_t(size), where)) v = v << 8 | static_cast<unsigned char>(c);
        return v;
    }
};
enum Mode { Bitmap = 0, Gray = 1, Indexed = 2, Rgb = 3, Cmyk = 4, Duotone = 8, Lab = 9 };

struct Resources { bool merged = true; int transparent = -1; };
Resources resourcesOf(std::string_view section) {
    Resources out;
    Bytes b{section};
    while (b.data.size() - b.at >= 12) {
        b.take(4, "resources");
        const auto id = b.number(2, "resources");
        const auto name = b.number(1, "resources");
        b.take(name + (name % 2 == 0), "resources");
        const auto size = b.number(4, "resources");
        const auto body = b.take(size, "resources");
        if (size % 2 && b.at < b.data.size()) b.take(1, "resources");
        if (id == 1057 && size >= 5) out.merged = body[4] != 0;
        if (id == 1047 && size >= 2) out.transparent = static_cast<unsigned char>(body[0]) << 8 | static_cast<unsigned char>(body[1]);
    }
    return out;
}

// One plane after another, as they are stored.
std::vector<std::uint8_t> planesOf(Bytes& b, std::size_t row, std::size_t rows, bool large) {
    const auto method = b.number(2, "pixels");
    require(method <= 1, "pixels", "the finished picture is stored in a way that is not known", ErrorCode::Unsupported);
    if (method == 0) {
        const auto raw = b.take(std::uint64_t(row) * rows, "pixels");
        return {raw.begin(), raw.end()};
    }
    std::vector<std::uint8_t> out(row * rows);
    std::vector<std::uint64_t> sizes(rows);
    for (auto& size : sizes) size = b.number(large ? 4 : 2, "pixels");
    for (std::size_t y = 0; y < rows; ++y) {
        const auto packed = b.take(sizes[y], "pixels");
        auto* to = &out[y * row];
        std::size_t x = 0;
        for (std::size_t i = 0; i < packed.size() && x < row;) {
            const int n = static_cast<signed char>(packed[i++]);
            if (n == -128) continue;
            const auto length = std::min<std::size_t>(std::size_t(n < 0 ? 1 - n : n + 1), row - x);
            require(i + (n < 0 ? 1 : length) <= packed.size(), "pixels", "a row is damaged");
            if (n < 0) std::fill_n(to + x, length, std::uint8_t(packed[i++]));
            else for (std::size_t k = 0; k < length; ++k) to[x + k] = std::uint8_t(packed[i++]);
            x += length;
        }
        require(x == row, "pixels", "a row is damaged");
    }
    return out;
}

std::array<float, 3> fromLab(float l, float a, float b) {
    const float fy = (l * 100 + 16) / 116, fx = fy + (a * 255 - 128) / 500, fz = fy - (b * 255 - 128) / 200;
    const auto back = [](float t) { return t > 6.f / 29 ? t * t * t : (t - 4.f / 29) * 108 / 841; };
    const float x = .9642f * back(fx), y = back(fy), z = .8249f * back(fz);  // D50, and from there to sRGB.
    const auto show = [](float v) { return std::clamp(v <= .0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - .055f, 0.f, 1.f); };
    return {show(3.1338561f * x - 1.6168667f * y - .4906146f * z), show(-.9787684f * x + 1.9161415f * y + .0334540f * z),
            show(.0719453f * x - .2289914f * y + 1.4052427f * z)};
}

Value read(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    Bytes b{source.bytes};
    b.take(4, "header");
    const auto version = b.number(2, "header");
    require(version == 1 || version == 2, "header", "unknown version");
    const bool large = version == 2;
    b.take(6, "header");
    const auto channels = std::size_t(b.number(2, "header"));
    const auto height = b.number(4, "header"), width = b.number(4, "header"), depth = b.number(2, "header"), mode = b.number(2, "header");
    require(channels >= 1 && channels <= 56 && (depth == 1 || depth == 8 || depth == 16 || depth == 32), "header", "invalid channels or depth");
    require(mode <= Cmyk || mode == Duotone || mode == Lab, "header", "multichannel pictures have no colours of their own; convert to RGB", ErrorCode::Unsupported);
    ImageAsset image;
    sized(image, settings, double(width), double(height), double(channels) * double(depth) / 8 + (depth > 8 ? 16 : 4));
    const auto palette = b.take(b.number(4, "palette"), "palette");
    const auto resources = resourcesOf(b.take(b.number(4, "resources"), "resources"));
    Bytes layers{b.take(b.number(large ? 8 : 4, "layers"), "layers")};
    // A negative count of layers says that the first extra channel is how transparent the finished picture is.
    bool transparent = false;
    if (layers.data.size() > (large ? 10u : 6u) && layers.number(large ? 8 : 4, "layers") >= 2) transparent = std::int16_t(layers.number(2, "layers")) < 0;
    require(resources.merged, "layers", "the file was saved without its finished picture; save it with \"Maximize Compatibility\"", ErrorCode::Unsupported);
    const std::size_t wanted = mode == Rgb || mode == Lab ? 3 : mode == Cmyk ? 4 : 1;
    require(channels >= wanted, "header", "too few channels for the colour mode");
    require(mode != Indexed || palette.size() >= 768, "palette", "has fewer than 256 colours");
    require((mode == Bitmap) == (depth == 1), "header", "the depth does not fit the colour mode");
    const std::size_t w = image.texture.width, h = image.texture.height, row = depth == 1 ? (w + 7) / 8 : w * (depth / 8), plane = row * h;
    const auto stored = planesOf(b, row, h * channels, large);
    const bool alpha = channels > wanted && mode != Bitmap && mode != Indexed;

    const auto at = [&](std::size_t channel, std::size_t x, std::size_t y) -> float {
        const auto* p = &stored[channel * plane + y * row];
        if (depth == 1) return p[x / 8] >> (7 - x % 8) & 1 ? 0.f : 1.f;  // A set bit is black.
        if (depth == 8) return float(p[x]) / 255;
        if (depth == 16) return float(p[x * 2] << 8 | p[x * 2 + 1]) / 65535;
        return std::bit_cast<float>(std::uint32_t(p[x * 4]) << 24 | std::uint32_t(p[x * 4 + 1]) << 16 | std::uint32_t(p[x * 4 + 2]) << 8 | p[x * 4 + 3]);
    };
    const auto pixel = [&](std::size_t x, std::size_t y) -> std::array<float, 4> {
        std::array<float, 4> c{0, 0, 0, alpha ? std::clamp(at(wanted, x, y), 0.f, 1.f) : 1.f};
        if (mode == Indexed) {
            const auto i = stored[y * row + x];
            for (std::size_t k = 0; k < 3; ++k) c[k] = float(static_cast<unsigned char>(palette[k * 256 + i])) / 255;
            if (int(i) == resources.transparent) c[3] = 0;
            return c;
        }
        if (mode == Rgb) for (std::size_t k = 0; k < 3; ++k) c[k] = at(k, x, y);
        else if (mode == Cmyk) for (std::size_t k = 0; k < 3; ++k) c[k] = at(k, x, y) * at(3, x, y);
        else if (mode == Lab) std::ranges::copy(fromLab(at(0, x, y), at(1, x, y), at(2, x, y)), c.begin());
        else c[0] = c[1] = c[2] = at(0, x, y);
        // Transparent pictures are stored in front of white.
        if (transparent && c[3] > 0 && c[3] < 1)
            for (std::size_t k = 0; k < 3; ++k) c[k] = std::max(0.f, (c[k] + c[3] - 1) / c[3]);
        return c;
    };
    image.bitDepth = std::uint32_t(depth);
    image.sourceChannels = std::uint32_t(channels);
    static constexpr const char* names[] = {"bitmap", "gray", "palette", "rgb", "cmyk", "", "", "", "gray", "lab"};
    image.sourceFormat = names[mode] + std::to_string(depth);
    if (depth <= 8) {
        std::vector<std::uint8_t> out(w * h * 4);
        for (std::size_t y = 0; y < h; ++y) for (std::size_t x = 0; x < w; ++x)
            for (std::size_t k = 0; const float v : pixel(x, y)) out[(y * w + x) * 4 + k++] = std::uint8_t(std::lround(std::clamp(v, 0.f, 1.f) * 255));
        store8(image, std::move(out));
    } else {
        std::vector<float> out(w * h * 4);
        const bool encoded = depth == 16 && settings.usage == Usage::Color;  // 32-bit pictures are linear.
        for (std::size_t y = 0; y < h; ++y) for (std::size_t x = 0; x < w; ++x)
            for (std::size_t k = 0; const float v : pixel(x, y)) { out[(y * w + x) * 4 + k] = encoded && k < 3 ? toLinear(v) : v; ++k; }
        storeFloat(image, std::move(out), depth == 32 || settings.usage == Usage::Data);
    }
    if (mode == Cmyk) losses.push_back({"header", "CMYK is turned into RGB without a colour profile, so colours differ from print"});
    if (channels > wanted + std::size_t(alpha)) losses.push_back({"channels", std::to_string(channels - wanted - std::size_t(alpha)) + " more channels are left out"});
    return image;
}
constexpr Reader all[]{{"psd", read}};
}
const std::span<const Reader> readers = all;
}
