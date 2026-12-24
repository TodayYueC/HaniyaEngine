#include "ImageParts.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace haniya::importers {
void setLamp(render::Light& light, base::Vec3 color, float intensity, float range) {
    const float most = std::max({color.x, color.y, color.z, 1e-6f});
    light.color = color * (1 / most);
    const float full = intensity * most;
    light.range = range > 0 ? range : std::max(1.f, std::sqrt(full / .05f));  // Up to where hardly any is left.
    light.intensity = full * 256 / (9 * light.range * light.range);
}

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

namespace {
// Reads any picture as if it had the size asked for.
class Sampler {
public:
    Sampler(const ImageAsset& image, std::uint32_t width, std::uint32_t height) : image_(&image), width_(width), height_(height) {
        if (render::traits(image.texture.format).compressed()) {
            own_ = take(uncompress(image));
            image_ = &own_;
        }
        size_ = render::bytesPerTexel(image_->texture.format);
    }
    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;
    float at(std::uint32_t x, std::uint32_t y, int channel) const {
        const auto& t = image_->texture;
        if (t.width == width_ && t.height == height_) return stored(x, y, channel);
        const float u = std::max(0.f, (float(x) + .5f) * float(t.width) / float(width_) - .5f), v = std::max(0.f, (float(y) + .5f) * float(t.height) / float(height_) - .5f);
        const auto x0 = std::min(std::uint32_t(u), t.width - 1), y0 = std::min(std::uint32_t(v), t.height - 1);
        const auto x1 = std::min(x0 + 1, t.width - 1), y1 = std::min(y0 + 1, t.height - 1);
        const float a = u - float(x0), b = v - float(y0);
        return (stored(x0, y0, channel) * (1 - a) + stored(x1, y0, channel) * a) * (1 - b) + (stored(x0, y1, channel) * (1 - a) + stored(x1, y1, channel) * a) * b;
    }

private:
    float stored(std::uint32_t x, std::uint32_t y, int channel) const {
        const auto& t = image_->texture;
        float out[4];
        texel(t, &t.pixels[(std::size_t(y) * t.width + x) * size_], out);
        return out[render::expandsR8(t) && channel < 3 ? 0 : channel];  // One channel shows as gray.
    }
    const ImageAsset* image_;
    ImageAsset own_;
    std::uint32_t width_, height_;
    std::size_t size_;
};
}

ImageAsset combine(const Channel (&from)[4], Usage usage, const Settings& settings) {
    ImageAsset out;
    std::uint32_t width = 1, height = 1;
    bool bytes = true;
    for (const auto& c : from)
        if (c.image) {
            const auto& t = c.image->texture;
            width = std::max(width, t.width), height = std::max(height, t.height);
            const auto kind = render::traits(t.format);
            bytes &= kind.compressed() ? t.format != render::PixelFormat::BC6H && t.format != render::PixelFormat::BC6HS : kind.bytes == kind.channels;
            if (&c == from || !out.sourceChannels) out.sourceFormat = c.image->sourceFormat, out.sourceChannels = 4, out.bitDepth = c.image->bitDepth, out.texture.wrap = t.wrap, out.texture.wrapV = t.wrapV, out.texture.filter = t.filter;
        }
    sized(out, settings, width, height, bytes ? 4 : 16);
    out.usage = usage;
    std::vector<float> values(std::size_t(width) * height * 4, 1.f);
    for (int c = 0; c < 4; ++c) {
        if (!from[c].image) continue;
        const Sampler read(*from[c].image, width, height);
        const bool decode = !bytes && usage == Usage::Color && c < 3 && from[c].image->texture.srgb;
        for (std::uint32_t y = 0; y < height; ++y)
            for (std::uint32_t x = 0; x < width; ++x) {
                float v = read.at(x, y, from[c].channel);
                if (from[c].invert) v = 1 - v;
                values[(std::size_t(y) * width + x) * 4 + std::size_t(c)] = decode ? toLinear(v) : v;
            }
    }
    if (bytes) {
        std::vector<std::uint8_t> pixels(values.size());
        for (std::size_t i = 0; i < values.size(); ++i) pixels[i] = std::uint8_t(std::lround(std::clamp(values[i], 0.f, 1.f) * 255));
        store8(out, std::move(pixels));
    } else storeFloat(out, std::move(values), false);
    return out;
}

bool isGray(const ImageAsset& image) {
    const Sampler read(image, image.texture.width, image.texture.height);
    for (std::uint32_t y = 0; y < image.texture.height; ++y)
        for (std::uint32_t x = 0; x < image.texture.width; ++x)
            if (const float r = read.at(x, y, 0); r != read.at(x, y, 1) || r != read.at(x, y, 2)) return false;
    return true;
}

void heightsToNormals(ImageAsset& image, float strength) {
    const auto w = image.texture.width, h = image.texture.height;
    const Sampler read(image, w, h);
    std::vector<float> normals(std::size_t(w) * h * 4, 1.f);
    const float scale = strength * float(w) / 200 / 2;  // Over the two texels between neighbours; both axes have texels of the same size.
    const auto next = [&](std::uint32_t at, std::uint32_t size, render::Wrap wrap, int step) {
        const auto to = std::int64_t(at) + step;
        if (to >= 0 && to < std::int64_t(size)) return std::uint32_t(to);
        return wrap == render::Wrap::Repeat ? std::uint32_t((to + size) % size) : at;
    };
    const auto wrapV = image.texture.wrapV.value_or(image.texture.wrap);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            const base::Vec3 n{(read.at(next(x, w, image.texture.wrap, -1), y, 0) - read.at(next(x, w, image.texture.wrap, 1), y, 0)) * scale,
                               (read.at(x, next(y, h, wrapV, 1), 0) - read.at(x, next(y, h, wrapV, -1), 0)) * scale, 1};
            const auto unit = n * (.5f / base::length(n));
            auto* to = &normals[(std::size_t(y) * w + x) * 4];
            to[0] = unit.x + .5f, to[1] = unit.y + .5f, to[2] = unit.z + .5f;
        }
    image.usage = Usage::Normal;
    image.alpha = false;
    image.texture.mipPixels.clear();
    std::vector<std::uint8_t> pixels(normals.size());
    for (std::size_t i = 0; i < normals.size(); ++i) pixels[i] = std::uint8_t(std::lround(normals[i] * 255));
    store8(image, std::move(pixels));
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
