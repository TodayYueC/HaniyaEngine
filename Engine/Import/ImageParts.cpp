#include "ImageParts.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace haniya::importers {
float toLinear(float v) { return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f); }

void sized(ImageAsset& image, const Settings& settings, double width, double height, double bytes) {
    require(width >= 1 && height >= 1, "header", "the image has no size");
    require(width <= UINT32_MAX && height <= UINT32_MAX, "header", "the image is too large", ErrorCode::OutOfRange);
    afford(settings, "header", width * height * bytes);
    image.usage = settings.usage;
    image.texture.width = std::uint32_t(width);
    image.texture.height = std::uint32_t(height);
}

void store8(ImageAsset& image, std::vector<std::uint8_t> pixels) {
    auto& t = image.texture;
    t.format = render::PixelFormat::RGBA8;
    t.srgb = image.usage == Usage::Color;
    t.pixels = std::move(pixels);
    for (std::size_t i = 3; i < t.pixels.size() && !image.alpha; i += 4) image.alpha = t.pixels[i] != 255;
}

void storeFloat(ImageAsset& image, std::vector<float> values, bool exact) {
    auto& t = image.texture;
    const bool full = exact || std::any_of(values.begin(), values.end(), [](float v) { return std::abs(v) > 65504.f && std::isfinite(v); });
    t.format = full ? render::PixelFormat::RGBA32F : render::PixelFormat::RGBA16F;
    t.srgb = false;
    t.mipmaps = true;
    t.pixels.resize(values.size() * (full ? 4 : 2));
    for (std::size_t i = 3; i < values.size() && !image.alpha; i += 4) image.alpha = values[i] < 1;
    if (full) std::memcpy(t.pixels.data(), values.data(), values.size() * 4);
    else for (std::size_t i = 0; i < values.size(); ++i) {
        const auto half = render::toHalf(values[i]);
        std::memcpy(&t.pixels[i * 2], &half, 2);
    }
}

void store16(ImageAsset& image, const std::uint16_t* pixels) {
    std::vector<float> values(std::size_t(image.texture.width) * image.texture.height * 4);
    for (std::size_t i = 0; i < values.size(); ++i) {
        const float v = float(pixels[i]) / 65535.f;
        values[i] = image.usage == Usage::Color && i % 4 != 3 ? toLinear(v) : v;
    }
    // Heights and other measurements need all 16 bits, which half floats do not have.
    storeFloat(image, std::move(values), image.usage == Usage::Data);
}

void storeFrames(ImageAsset& image, const std::uint8_t* pixels, std::span<const float> seconds, const Settings& settings, std::vector<Loss>& losses) {
    auto& t = image.texture;
    const std::size_t count = seconds.size(), row = std::size_t(t.width) * 4, frame = row * t.height;
    if (count > 1 && settings.frames == Frames::First)
        losses.push_back({"frames", "only the first of " + std::to_string(count) + " frames is used; { frames: \"sheet\" } or \"array\" keeps all"});
    if (count < 2 || settings.frames == Frames::First) return store8(image, {pixels, pixels + frame});
    image.frameSeconds.assign(seconds.begin(), seconds.end());
    if (settings.frames == Frames::Array) {
        t.dimension = render::TextureDimension::Tex2DArray;
        t.layers = std::uint32_t(count);
        return store8(image, {pixels, pixels + frame * count});
    }
    // As near to a square as whole frames allow.
    const auto columns = std::clamp<std::size_t>(std::size_t(std::ceil(std::sqrt(double(count) * t.height / t.width))), 1, count);
    const auto rows = (count + columns - 1) / columns;
    afford(settings, "frames", double(frame) * double(columns * rows));
    std::vector<std::uint8_t> sheet(frame * columns * rows);
    for (std::size_t i = 0; i < count; ++i)
        for (std::size_t y = 0; y < t.height; ++y)
            std::memcpy(&sheet[((i / columns) * t.height + y) * row * columns + (i % columns) * row], pixels + i * frame + y * row, row);
    image.frameColumns = std::uint32_t(columns);
    t.width *= std::uint32_t(columns);
    t.height *= std::uint32_t(rows);
    store8(image, std::move(sheet));
}

void turn(render::TextureData& t, int orientation) {
    if (orientation < 2 || orientation > 8) return;
    const std::size_t w = t.width, h = t.height, size = render::bytesPerTexel(t.format);
    const bool swap = orientation >= 5;
    std::vector<std::uint8_t> out(t.pixels.size());
    for (std::size_t y = 0; y < h; ++y)
        for (std::size_t x = 0; x < w; ++x) {
            // Where the stored texel belongs in the upright picture.
            const auto right = w - 1 - x, down = h - 1 - y;
            const std::size_t to[2] = {
                orientation == 2 || orientation == 3 ? right : orientation == 4 ? x : orientation == 5 || orientation == 8 ? y : down,
                orientation == 2 ? y : orientation == 3 || orientation == 4 ? down : orientation == 5 || orientation == 6 ? x : right};
            std::memcpy(&out[(to[1] * (swap ? h : w) + to[0]) * size], &t.pixels[(y * w + x) * size], size);
        }
    t.pixels = std::move(out);
    if (swap) std::swap(t.width, t.height);
}
}
