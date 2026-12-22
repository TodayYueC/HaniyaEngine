// Texture mipmap generation, multi-format/dimension upload and atlas patching for GpuDevice.
#include "DeviceObjects.hpp"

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

gpu::Format mapFormat(const render::TextureData& t, bool expandR8) noexcept {
    switch (t.format) {
    case render::PixelFormat::RGBA8: return t.srgb ? gpu::Format::RGBA8Srgb : gpu::Format::RGBA8Unorm;
    case render::PixelFormat::R8:
        return expandR8 ? (t.srgb ? gpu::Format::RGBA8Srgb : gpu::Format::RGBA8Unorm) : gpu::Format::R8Unorm;
    case render::PixelFormat::RG8: return gpu::Format::RG8Unorm;
    case render::PixelFormat::RGBA16F: return gpu::Format::RGBA16Float;
    case render::PixelFormat::RGBA32F: return gpu::Format::RGBA32Float;
    case render::PixelFormat::R16F: return gpu::Format::R16Float;
    case render::PixelFormat::R32F: return gpu::Format::R32Float;
    case render::PixelFormat::D32F: return gpu::Format::D32Float;
    }
    return gpu::Format::RGBA8Unorm;
}

gpu::TextureDimension mapDimension(render::TextureDimension d) noexcept {
    switch (d) {
    case render::TextureDimension::Tex2D: return gpu::TextureDimension::Tex2D;
    case render::TextureDimension::Cube: return gpu::TextureDimension::Cube;
    case render::TextureDimension::Tex2DArray: return gpu::TextureDimension::Tex2DArray;
    }
    return gpu::TextureDimension::Tex2D;
}

std::uint32_t mapTextureUsage(const render::TextureData& t) noexcept {
    using U = render::TextureUsage;
    std::uint32_t out = 0;
    if (render::hasUsage(t.usage, U::Sampled)) out |= gpu::Sampled;
    if (render::hasUsage(t.usage, U::RenderTarget))
        out |= (t.format == render::PixelFormat::D32F ? gpu::DepthTarget : gpu::RenderTarget);
    if (render::hasUsage(t.usage, U::Storage)) out |= gpu::StorageImage;
    if (render::hasUsage(t.usage, U::TransferSrc)) out |= gpu::CopySource;
    if (render::hasUsage(t.usage, U::TransferDst)) out |= gpu::CopyDestination;
    if (!t.pixels.empty()) out |= gpu::CopyDestination;
    return out;
}
}

Status prepareMipmaps(render::TextureData& texture) {
    if (auto error = render::validate(texture)) return error;
    if (texture.format != render::PixelFormat::RGBA8 || texture.dimension != render::TextureDimension::Tex2D ||
        texture.filter != render::Filter::Linear || texture.pixels.empty() ||
        render::hasUsage(texture.usage, render::TextureUsage::Storage) ||
        render::hasUsage(texture.usage, render::TextureUsage::RenderTarget))
        return {};
    auto width = texture.width, height = texture.height;
    texture.mipPixels.resize(render::mipBytes(width, height));
    const auto* source = texture.pixels.data();
    auto* next = texture.mipPixels.data();
    while (width > 1 || height > 1) {
        (texture.srgb ? downsample<true> : downsample<false>)(source, next, width, height);
        source = next;
        width = std::max(1u, width / 2);
        height = std::max(1u, height / 2);
        next += std::size_t(width) * height * 4;
    }
    return {};
}

Result<std::uint32_t> GpuDevice::Impl::samplerFor(render::Filter filter, render::Wrap wrap) {
    const int which = (filter == render::Filter::Nearest ? 0 : 2) + (wrap == render::Wrap::Clamp ? 1 : 0);
    if (!samplers[which]) {
        gpu::SamplerDesc s;
        s.filter = s.mipFilter = filter == render::Filter::Nearest ? gpu::Filter::Nearest : gpu::Filter::Linear;
        s.address = wrap == render::Wrap::Clamp ? gpu::AddressMode::Clamp : gpu::AddressMode::Repeat;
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
    desc.format = mapFormat(texture, expandR8);
    desc.usage = mapTextureUsage(texture);
    desc.label = "texture";
    desc.dimension = mapDimension(texture.dimension);
    desc.layers = layers;
    const bool wantMips = texture.format == render::PixelFormat::RGBA8 &&
        texture.dimension == render::TextureDimension::Tex2D && texture.filter == render::Filter::Linear &&
        !texture.append.previous && !texture.pixels.empty() &&
        !(desc.usage & (gpu::RenderTarget | gpu::DepthTarget | gpu::StorageImage));
    if (wantMips)
        desc.mips = std::bit_width(std::max(texture.width, texture.height));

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
            const auto* previous = texture.pixels.data();
            auto prepared = std::span(texture.mipPixels);
            auto width = desc.width, height = desc.height;
            for (unsigned level = 1; level < desc.mips; ++level) {
                const auto w = std::max(1u, width / 2), h = std::max(1u, height / 2);
                const auto length = std::size_t{w} * h * 4;
                std::span<const std::uint8_t> pixelsAtLevel;
                if (!prepared.empty()) {
                    pixelsAtLevel = prepared.first(length);
                    prepared = prepared.subspan(length);
                } else {
                    if (level == 1) scratch.resize(length);
                    (texture.srgb ? downsample<true> : downsample<false>)(previous, scratch.data(), width, height);
                    pixelsAtLevel = std::span(scratch.data(), length);
                    previous = scratch.data();
                }
                if (auto r = d.upload(handle, std::as_bytes(pixelsAtLevel), level, 0); std::holds_alternative<Error>(r))
                    return fail(std::get<Error>(r));
                impl_->uploadedBytes += pixelsAtLevel.size();
                width = w;
                height = h;
            }
        }
    }

    Impl::Object o;
    o.texture = handle;
    o.dimension = texture.dimension;
    o.filter = texture.filter;
    o.wrap = texture.wrap;
    if (desc.usage & gpu::Sampled) {
        auto samplerSlot = impl_->samplerFor(texture.filter, texture.wrap);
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
