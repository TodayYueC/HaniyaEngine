// Texture mipmap generation, multi-format/dimension upload and atlas patching for GpuDevice.
#include "DeviceObjects.hpp"

#include <haniya/render/Half.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace haniya::renderer {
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
                    if (srgb && c < 3) {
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
                        sum[c] += weight * (srgb && c < 3 ? tables->linear[p[c]] : p[c]);
                }
            for (int c = 0; c < 4; ++c) {
                const auto v = (sum[c] + area / 2) / area;
                dst[c] = srgb && c < 3 ? tables->encoded[v] : std::uint8_t(v);
            }
        }
    }
}

// The same box filter for any format and for volumes, one value at a time.
void downsampleAny(render::PixelTraits format, const std::uint8_t* src, std::uint8_t* dst, unsigned width, unsigned height, unsigned depth) {
    const std::size_t channels = format.channels, size = format.bytes / channels;
    const bool unorm = format.values == render::PixelValues::Unorm;
    const auto load = [&]<class T>(T, const std::uint8_t* p) {
        T v;
        std::memcpy(&v, p, sizeof v);
        return v;
    };
    const auto read = [&](const std::uint8_t* p) -> float {
        if (size == 1) return *p;
        if (size == 4) return load(0.f, p);
        const auto v = load(std::uint16_t{}, p);
        return unorm ? float(v) : render::fromHalf(v);
    };
    const auto write = [&](std::uint8_t* p, double v) {
        const auto store = [&](auto value) { std::memcpy(p, &value, sizeof value); };
        if (size == 1) store(std::uint8_t(v + .5));
        else if (size == 4) store(float(v));
        else store(unorm ? std::uint16_t(v + .5) : render::toHalf(float(v)));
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

void smaller(bool srgb, render::PixelFormat format, const std::uint8_t* src, std::uint8_t* dst, unsigned width, unsigned height, unsigned depth) {
    if (format == render::PixelFormat::RGBA8 && depth == 1) (srgb ? downsample<true> : downsample<false>)(src, dst, width, height);
    else downsampleAny(render::traits(format), src, dst, width, height, depth);
}

gpu::TextureDimension mapDimension(render::TextureDimension d) noexcept {
    switch (d) {
    case render::TextureDimension::Tex2D: return gpu::TextureDimension::Tex2D;
    case render::TextureDimension::Cube: return gpu::TextureDimension::Cube;
    case render::TextureDimension::Tex2DArray: return gpu::TextureDimension::Tex2DArray;
    case render::TextureDimension::Tex3D: return gpu::TextureDimension::Tex3D;
    }
    return gpu::TextureDimension::Tex2D;
}

std::uint32_t mapTextureUsage(const render::TextureData& t) noexcept {
    using U = render::TextureUsage;
    std::uint32_t out = gpu::CopySource;  // For Options::reads.
    if (render::hasUsage(t.usage, U::Sampled)) out |= gpu::Sampled;
    if (render::hasUsage(t.usage, U::RenderTarget))
        out |= (t.format == render::PixelFormat::D32F ? gpu::DepthTarget : gpu::RenderTarget);
    if (render::hasUsage(t.usage, U::Storage)) out |= gpu::StorageImage;
    if (render::hasUsage(t.usage, U::TransferDst)) out |= gpu::CopyDestination;
    if (!t.pixels.empty()) out |= gpu::CopyDestination;
    return out;
}
}

Status prepareMipmaps(render::TextureData& texture) {
    if (auto error = render::validate(texture)) return error;
    if (texture.format == render::PixelFormat::R8 || !render::makesMipmaps(texture)) return {};
    const auto traits = render::traits(texture.format);
    const bool volume = texture.dimension == render::TextureDimension::Tex3D;
    texture.mipPixels.resize(render::levelBytes(texture));
    auto* next = texture.mipPixels.data();
    for (std::uint32_t layer = 0; layer < (volume ? 1 : texture.layers); ++layer) {
        auto width = texture.width, height = texture.height, depth = volume ? texture.layers : 1u;
        const auto* source = texture.pixels.data() + std::size_t(layer) * width * height * traits.bytes;
        while (width > 1 || height > 1 || depth > 1) {
            smaller(texture.srgb, texture.format, source, next, width, height, depth);
            source = next;
            width = std::max(1u, width / 2);
            height = std::max(1u, height / 2);
            depth = std::max(1u, depth / 2);
            next += std::size_t(width) * height * depth * traits.bytes;
        }
    }
    return {};
}

static gpu::AddressMode mapWrap(render::Wrap wrap) noexcept {
    switch (wrap) {
    case render::Wrap::Repeat: return gpu::AddressMode::Repeat;
    case render::Wrap::Clamp: return gpu::AddressMode::Clamp;
    case render::Wrap::Mirror: return gpu::AddressMode::Mirror;
    }
    return gpu::AddressMode::Repeat;
}

Result<std::uint32_t> GpuDevice::Impl::samplerFor(render::Filter filter, render::Wrap wrap, std::optional<render::Wrap> wrapV) {
    const auto vertical = wrapV.value_or(wrap);
    const std::size_t which = (filter == render::Filter::Nearest ? 0 : 9) + std::size_t(wrap) * 3 + std::size_t(vertical);
    if (!samplers[which]) {
        gpu::SamplerDesc s;
        s.filter = s.mipFilter = filter == render::Filter::Nearest ? gpu::Filter::Nearest : gpu::Filter::Linear;
        s.address = mapWrap(wrap);
        s.addressV = mapWrap(vertical);
        if (filter == render::Filter::Linear) s.anisotropy = 8;  // floors and walls seen at a grazing angle
        s.label = "texture sampler";
        HANIYA_TRY(sampler, device->createSampler(s));
        auto slot = device->bindless(sampler);
        if (auto* error = std::get_if<Error>(&slot)) {
            device->destroy(sampler);
            return *error;
        }
        samplers[which] = sampler;
        samplerSlots[which] = std::get<std::uint32_t>(slot);
    }
    return samplerSlots[which];
}

Result<std::uint64_t> GpuDevice::upload(const render::TextureData& texture) {
    if (auto error = render::validate(texture)) return *error;
    auto& d = *impl_->device;
    const bool expandR8 = render::expandsR8(texture);
    const std::uint32_t layers = texture.dimension == render::TextureDimension::Cube ? 6u : texture.layers;
    gpu::TextureDesc desc;
    desc.width = texture.width;
    desc.height = texture.height;
    desc.format = expandR8 || texture.format == render::PixelFormat::RGBA8 ? texture.srgb ? gpu::Format::RGBA8Srgb : gpu::Format::RGBA8Unorm
                                                                          : detail::mapPixelFormat(texture.format);
    desc.usage = mapTextureUsage(texture);
    desc.label = "texture";
    desc.dimension = mapDimension(texture.dimension);
    desc.layers = layers;
    const bool wantMips = render::makesMipmaps(texture);
    const auto uploadFormat = expandR8 ? render::PixelFormat::RGBA8 : texture.format;
    if (render::hasLevels(texture))
        desc.mips = std::bit_width(std::max({texture.width, texture.height, texture.dimension == render::TextureDimension::Tex3D ? layers : 1u}));

    HANIYA_TRY(handle, d.createTexture(desc));
    auto fail = [&](Error e) -> Result<std::uint64_t> {
        d.destroy(handle);
        return e;
    };

    if (!texture.pixels.empty()) {
        std::vector<std::uint8_t> scratch;
        const std::size_t texels = std::size_t{texture.width} * texture.height;
        const std::size_t layerBytes = texels * render::bytesPerTexel(texture.format);
        for (std::uint32_t layer = 0; layer < layers; ++layer) {
            std::span<const std::uint8_t> src(texture.pixels.data() + layer * layerBytes, layerBytes);
            if (expandR8) {
                scratch.resize(texels * 4);
                for (std::size_t i = 0; i < texels; ++i) {
                    scratch[i * 4] = scratch[i * 4 + 1] = scratch[i * 4 + 2] = src[i];
                    scratch[i * 4 + 3] = 255;
                }
                src = scratch;
            }
            if (auto r = d.upload(handle, std::as_bytes(src), 0, layer); std::holds_alternative<Error>(r))
                return fail(std::get<Error>(r));
            impl_->uploadedBytes += src.size();
        }
        if (wantMips && desc.mips > 1) {
            const auto traits = render::traits(uploadFormat);
            const bool volume = texture.dimension == render::TextureDimension::Tex3D;
            const auto images = volume ? 1u : layers;  // Each with levels of its own.
            auto prepared = std::span(texture.mipPixels);
            for (std::uint32_t image = 0; image < images; ++image) {
                std::vector<std::uint8_t> level0;  // Only when the pixels were expanded.
                if (expandR8) level0.swap(scratch);
                const auto* previous = expandR8 ? level0.data() : texture.pixels.data() + image * layerBytes;
                auto width = desc.width, height = desc.height, depth = volume ? layers : 1u;
                for (unsigned level = 1; level < desc.mips; ++level) {
                    const auto w = std::max(1u, width / 2), h = std::max(1u, height / 2), slices = std::max(1u, depth / 2);
                    const auto slice = std::size_t{w} * h * traits.bytes;
                    std::span<const std::uint8_t> pixelsAtLevel;
                    if (!prepared.empty()) {
                        pixelsAtLevel = prepared.first(slice * slices);
                        prepared = prepared.subspan(slice * slices);
                    } else {
                        if (level == 1) scratch.resize(slice * slices);
                        smaller(texture.srgb, uploadFormat, previous, scratch.data(), width, height, depth);
                        pixelsAtLevel = std::span(scratch.data(), slice * slices);
                        previous = scratch.data();
                    }
                    for (std::uint32_t z = 0; z < slices; ++z)
                        if (auto r = d.upload(handle, std::as_bytes(pixelsAtLevel.subspan(z * slice, slice)), level, volume ? z : image); std::holds_alternative<Error>(r))
                            return fail(std::get<Error>(r));
                    impl_->uploadedBytes += pixelsAtLevel.size();
                    width = w, height = h, depth = slices;
                }
            }
        }
    }

    Impl::Object o;
    o.texture = handle;
    o.dimension = texture.dimension;
    o.format = texture.format;
    o.filter = texture.filter;
    o.wrap = texture.wrap;
    o.wrapV = texture.wrapV.value_or(texture.wrap);
    if (desc.usage & gpu::Sampled) {
        auto samplerSlot = impl_->samplerFor(texture.filter, texture.wrap, texture.wrapV);
        if (auto* error = std::get_if<Error>(&samplerSlot))
            return fail(*error);
        auto slot = d.bindless(handle);
        if (auto* error = std::get_if<Error>(&slot))
            return fail(*error);
        o.textureSlot = std::get<std::uint32_t>(slot);
        o.samplerSlot = std::get<std::uint32_t>(samplerSlot);
    }
    const auto id = impl_->next++;
    impl_->objects.emplace(id, std::move(o));
    return id;
}

Result<bool> GpuDevice::uploadAtlas(std::uint64_t object, const render::TextureData& texture) {
    const auto* target = impl_->find(object);
    const auto& a = texture.append;
    if (!target || !target->texture || !a.previous || texture.format != render::PixelFormat::R8 ||
        texture.dimension != render::TextureDimension::Tex2D || texture.srgb ||
        a.x0 >= a.x1 || a.y0 >= a.y1 || a.x1 > texture.width || a.y1 > texture.height ||
        texture.pixels.size() != std::size_t{texture.width} * texture.height)
        return false;
    const auto width = a.x1 - a.x0, height = a.y1 - a.y0;
    std::vector<std::uint8_t> rgba(std::size_t{width} * height * 4);
    auto* out = rgba.data();
    for (auto y = a.y0; y < a.y1; ++y) {
        const auto* row = texture.pixels.data() + std::size_t{y} * texture.width + a.x0;
        for (std::uint32_t x = 0; x < width; ++x, out += 4) {
            out[0] = out[1] = out[2] = row[x];
            out[3] = 255;
        }
    }
    auto result = impl_->device->uploadRegion(target->texture, a.x0, a.y0, width, height, std::as_bytes(std::span(rgba)));
    if (auto* error = std::get_if<Error>(&result)) {
        if (error->code == ErrorCode::Unsupported) return false;
        return *error;
    }
    impl_->uploadedBytes += rgba.size();
    ++impl_->partialUploads;
    return true;
}
}
