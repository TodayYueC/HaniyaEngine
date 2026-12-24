// Smaller levels of textures on the CPU, with a box filter.
#include <haniya/render/Half.hpp>
#include <haniya/render/Mipmaps.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace haniya::render {
namespace {
// Filter colour in linear light. Keep pow out of the upload loop; alpha and
// data channels (including encoded normal vectors) are already linear.
struct SrgbTables {
    std::array<unsigned, 256> linear;
    std::array<std::uint8_t, 16384> encoded;
    static const SrgbTables& get() {
        static const SrgbTables tables;
        return tables;
    }
    SrgbTables() {
        for (unsigned i = 0; i < linear.size(); ++i) {
            const double v = i / 255.0;
            linear[i] = unsigned(0.5 + 16383 * (v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4)));
        }
        for (unsigned i = 0; i < encoded.size(); ++i) {
            const double v = i / 16383.0;
            encoded[i] = std::uint8_t(0.5 + 255 * (v <= .0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - .055));
        }
    }
};

struct Footprint {
    unsigned count, weights[3];
};
Footprint footprint(unsigned size, unsigned pos) {
    if (size == 1) return {1, {1}};
    if (size % 2 == 0) return {2, {size / 2, size / 2}};
    return {3, {size / 2 - pos, size / 2, pos + 1}};
}

template<bool srgb>
void downsample(const std::uint8_t* src, std::uint8_t* dst, unsigned width, unsigned height) {
    const auto* tables = srgb ? &SrgbTables::get() : nullptr;
    const auto w = std::max(1u, width / 2), h = std::max(1u, height / 2);
    const auto area = std::uint64_t{width} * height;
    for (unsigned y = 0; y < h; ++y) {
        const auto* row = src + std::size_t{y} * 8 * width;
        if ((width | height) % 2 == 0) {
            for (unsigned x = 0; x < w; ++x, row += 8, dst += 4) {
                const auto* next = row + width * 4;
                for (int c = 0; c < 4; ++c) {
                    if (tables && c < 3) {
                        const auto& l = tables->linear;
                        dst[c] = tables->encoded[(l[row[c]] + l[row[c + 4]] + l[next[c]] + l[next[c + 4]] + 2) / 4];
                    } else {
                        dst[c] = std::uint8_t((row[c] + row[c + 4] + next[c] + next[c + 4] + 2) / 4);
                    }
                }
            }
            continue;
        }
        const auto fy = footprint(height, y);
        for (unsigned x = 0; x < w; ++x, dst += 4) {
            const auto fx = footprint(width, x);
            std::uint64_t sum[4]{};
            for (unsigned j = 0; j < fy.count; ++j)
                for (unsigned i = 0; i < fx.count; ++i) {
                    const auto* p = row + 4 * (j * width + x * 2 + i);
                    const auto weight = std::uint64_t{fy.weights[j]} * fx.weights[i];
                    for (int c = 0; c < 4; ++c)
                        sum[c] += weight * (tables && c < 3 ? tables->linear[p[c]] : p[c]);
                }
            for (int c = 0; c < 4; ++c) {
                const auto v = (sum[c] + area / 2) / area;
                dst[c] = tables && c < 3 ? tables->encoded[v] : std::uint8_t(v);
            }
        }
    }
}

// The same box filter for any format and for volumes, one value at a time.
void downsampleAny(PixelTraits format, const std::uint8_t* src, std::uint8_t* dst, unsigned width, unsigned height, unsigned depth) {
    const std::size_t channels = format.channels, size = format.bytes / channels;
    const bool unorm = format.values == PixelValues::Unorm;
    const auto load = [&]<class T>(T, const std::uint8_t* p) {
        T v;
        std::memcpy(&v, p, sizeof v);
        return v;
    };
    const auto read = [&](const std::uint8_t* p) -> float {
        if (size == 1) return *p;
        if (size == 4) return load(0.f, p);
        const auto v = load(std::uint16_t{}, p);
        return unorm ? float(v) : fromHalf(v);
    };
    const auto write = [&](std::uint8_t* p, double v) {
        const auto store = [&](auto value) { std::memcpy(p, &value, sizeof value); };
        if (size == 1) store(std::uint8_t(v + .5));
        else if (size == 4) store(float(v));
        else store(unorm ? std::uint16_t(v + .5) : toHalf(float(v)));
    };
    const auto w = std::max(1u, width / 2), h = std::max(1u, height / 2), d = std::max(1u, depth / 2);
    const double volume = double(width) * height * depth;
    for (unsigned z = 0; z < d; ++z) {
        const auto fz = footprint(depth, z);
        for (unsigned y = 0; y < h; ++y) {
            const auto fy = footprint(height, y);
            const auto* row = src + (std::size_t{z} * 2 * height + std::size_t{y} * 2) * width * channels * size;
            for (unsigned x = 0; x < w; ++x) {
                const auto fx = footprint(width, x);
                for (std::size_t c = 0; c < channels; ++c, dst += size) {
                    double sum = 0;
                    for (unsigned k = 0; k < fz.count; ++k)
                        for (unsigned j = 0; j < fy.count; ++j)
                            for (unsigned i = 0; i < fx.count; ++i)
                                sum += double(fz.weights[k]) * fy.weights[j] * fx.weights[i] *
                                       read(row + (((std::size_t{k} * height + j) * width + x * 2 + i) * channels + c) * size);
                    write(dst, sum / volume);
                }
            }
        }
    }
}

}

void smaller(bool srgb, PixelFormat format, const std::uint8_t* src, std::uint8_t* dst, unsigned width, unsigned height, unsigned depth) {
    if (format == PixelFormat::RGBA8 && depth == 1) (srgb ? downsample<true> : downsample<false>)(src, dst, width, height);
    else downsampleAny(traits(format), src, dst, width, height, depth);
}

Status prepareMipmaps(TextureData& texture) {
    if (auto error = validate(texture)) return error;
    if (texture.format == PixelFormat::R8 || !texture.mipPixels.empty() || !makesMipmaps(texture)) return {};
    const auto format = traits(texture.format);
    const bool volume = texture.dimension == TextureDimension::Tex3D;
    texture.mipPixels.resize(levelBytes(texture));
    auto* next = texture.mipPixels.data();
    for (std::uint32_t layer = 0; layer < (volume ? 1 : texture.layers); ++layer) {
        auto width = texture.width, height = texture.height, depth = volume ? texture.layers : 1u;
        const auto* source = texture.pixels.data() + std::size_t(layer) * width * height * format.bytes;
        while (width > 1 || height > 1 || depth > 1) {
            smaller(texture.srgb, texture.format, source, next, width, height, depth);
            source = next;
            width = std::max(1u, width / 2);
            height = std::max(1u, height / 2);
            depth = std::max(1u, depth / 2);
            next += std::size_t(width) * height * depth * format.bytes;
        }
    }
    return {};
}
}
