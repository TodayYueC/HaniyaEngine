// Multi-format/dimension texture upload and atlas patching for GpuDevice.
#include "DeviceObjects.hpp"

#include <haniya/render/Mipmaps.hpp>

#include <algorithm>
#include <bit>

namespace haniya::renderer {
namespace {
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
    const std::size_t which = std::size_t(filter) * 9 + std::size_t(wrap) * 3 + std::size_t(vertical);
    if (!samplers[which]) {
        gpu::SamplerDesc s;
        s.filter = s.mipFilter = filter == render::Filter::Nearest ? gpu::Filter::Nearest : gpu::Filter::Linear;
        s.address = mapWrap(wrap);
        s.addressV = mapWrap(vertical);
        if (filter == render::Filter::Crisp) s.magFilter = gpu::Filter::Nearest;
        // Floors and walls seen at a grazing angle. Some graphics cards then smooth close up too, whatever magFilter says.
        else if (filter != render::Filter::Nearest) s.anisotropy = 8;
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
    desc.format = detail::mapPixelFormat(expandR8 ? render::PixelFormat::RGBA8 : texture.format, texture.srgb);
    desc.usage = mapTextureUsage(texture);
    desc.label = "texture";
    desc.dimension = mapDimension(texture.dimension);
    desc.layers = layers;
    const auto uploadFormat = expandR8 ? render::PixelFormat::RGBA8 : texture.format;
    if (!texture.mipPixels.empty()) desc.mips = 1 + render::preparedLevels(texture);
    else if (render::hasLevels(texture))
        desc.mips = std::bit_width(std::max({texture.width, texture.height, texture.dimension == render::TextureDimension::Tex3D ? layers : 1u}));

    HANIYA_TRY(handle, d.createTexture(desc));
    auto fail = [&](Error e) -> Result<std::uint64_t> {
        d.destroy(handle);
        return e;
    };

    if (!texture.pixels.empty()) {
        std::vector<std::uint8_t> scratch;
        const std::size_t texels = std::size_t{texture.width} * texture.height;
        const std::size_t layerBytes = std::size_t(render::imageBytes(texture.format, texture.width, texture.height));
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
        if (desc.mips > 1) {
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
                    const auto slice = std::size_t(render::imageBytes(uploadFormat, w, h));
                    std::span<const std::uint8_t> pixelsAtLevel;
                    if (!prepared.empty()) {
                        pixelsAtLevel = prepared.first(slice * slices);
                        prepared = prepared.subspan(slice * slices);
                    } else {
                        if (level == 1) scratch.resize(slice * slices);
                        render::smaller(texture.srgb, uploadFormat, previous, scratch.data(), width, height, depth);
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
