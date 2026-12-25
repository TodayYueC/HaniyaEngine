// Multi-format/dimension texture upload and changes in place for GpuDevice.
#include "DeviceObjects.hpp"

#include <haniya/render/Mipmaps.hpp>

#include <algorithm>
#include <bit>
#include <cstring>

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

namespace {
// Every level and layer of a texture as the adapter takes them.
struct Levels {
    std::vector<gpu::TexturePixels> all;
    std::vector<std::vector<std::uint8_t>> own;  // Those that are not in the texture itself.
    std::uint64_t bytes = 0;

    std::span<const std::uint8_t> keep(std::vector<std::uint8_t> pixels) { return own.emplace_back(std::move(pixels)); }
    void add(std::span<const std::uint8_t> pixels, std::uint32_t mip, std::uint32_t layer) {
        all.push_back({std::as_bytes(pixels), mip, layer});
        bytes += pixels.size();
    }
};

Levels levelsOf(const render::TextureData& texture, bool expandR8, const gpu::TextureDesc& desc) {
    Levels out;
    const std::size_t texels = std::size_t{texture.width} * texture.height;
    const std::size_t layerBytes = std::size_t(render::imageBytes(texture.format, texture.width, texture.height));
    const auto uploadFormat = expandR8 ? render::PixelFormat::RGBA8 : texture.format;
    const auto firstBytes = expandR8 ? texels * 4 : layerBytes;
    const bool volume = texture.dimension == render::TextureDimension::Tex3D;
    std::span<const std::uint8_t> first = texture.pixels;  // Of all layers.
    if (expandR8) {
        std::vector<std::uint8_t> rgba(firstBytes * desc.layers);
        for (std::size_t i = 0; i < texels * desc.layers; ++i) {
            rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = texture.pixels[i];
            rgba[i * 4 + 3] = 255;
        }
        first = out.keep(std::move(rgba));
    }
    for (std::uint32_t layer = 0; layer < desc.layers; ++layer) out.add(first.subspan(layer * firstBytes, firstBytes), 0, layer);
    if (desc.mips == 1) return out;
    auto prepared = std::span(texture.mipPixels);
    for (std::uint32_t image = 0; image < (volume ? 1u : desc.layers); ++image) {  // Each with levels of its own.
        const auto* previous = first.data() + image * firstBytes;
        auto width = desc.width, height = desc.height, depth = volume ? desc.layers : 1u;
        for (unsigned level = 1; level < desc.mips; ++level) {
            const auto w = std::max(1u, width / 2), h = std::max(1u, height / 2), slices = std::max(1u, depth / 2);
            const auto slice = std::size_t(render::imageBytes(uploadFormat, w, h));
            std::span<const std::uint8_t> pixels;
            if (!prepared.empty()) {
                pixels = prepared.first(slice * slices);
                prepared = prepared.subspan(slice * slices);
            } else {
                std::vector<std::uint8_t> smaller(slice * slices);
                render::smaller(texture.srgb, uploadFormat, previous, smaller.data(), width, height, depth);
                pixels = out.keep(std::move(smaller));
                previous = pixels.data();
            }
            for (std::uint32_t z = 0; z < slices; ++z) out.add(pixels.subspan(z * slice, slice), level, volume ? z : image);
            width = w, height = h, depth = slices;
        }
    }
    return out;
}
}  // namespace

Result<std::uint64_t> GpuDevice::upload(const render::TextureData& texture) {
    HANIYA_TRY(fresh, Impl::make(*impl_->device, texture, false));
    return impl_->take(*fresh);
}

Result<std::unique_ptr<GpuDevice::Impl::Fresh>> GpuDevice::Impl::make(gpu::Device& d, const render::TextureData& texture, bool aside) {
    if (auto error = render::validate(texture)) return *error;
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
    if (!texture.mipPixels.empty()) desc.mips = 1 + render::preparedLevels(texture);
    else if (render::hasLevels(texture))
        desc.mips = std::bit_width(std::max({texture.width, texture.height, texture.dimension == render::TextureDimension::Tex3D ? layers : 1u}));

    auto fresh = std::make_unique<Fresh>(d);
    auto& o = fresh->object;
    HANIYA_TRY(handle, d.createTexture(desc));
    o.texture = handle;
    if (!texture.pixels.empty()) {
        const auto levels = levelsOf(texture, expandR8, desc);
        if (aside) {
            if (auto e = d.fill(handle, levels.all)) return *e;
        } else {
            for (const auto& each : levels.all)
                if (auto r = d.upload(handle, each.pixels, each.mip, each.layer); std::holds_alternative<Error>(r)) return std::get<Error>(r);
        }
        fresh->bytes = levels.bytes;
    }
    o.dimension = texture.dimension;
    o.format = texture.format;
    o.filter = texture.filter;
    o.wrap = texture.wrap;
    o.wrapV = texture.wrapV.value_or(texture.wrap);
    if (desc.usage & gpu::Sampled) {
        HANIYA_TRY(slot, d.bindless(handle));
        o.textureSlot = slot;
    }
    return fresh;
}

Result<bool> GpuDevice::updateTexture(std::uint64_t object, const render::TextureData& texture, std::span<const render::TextureRegion> regions) {
    const auto* target = impl_->find(object);
    // Smaller levels take more around a region than what changed, so all of them are made and sent again.
    if (!target || !target->texture || regions.empty() || render::hasLevels(texture)) return false;
    std::uint64_t changed = 0;
    for (const auto& r : regions) changed += std::uint64_t(r.width) * r.height;
    if (changed * 2 > std::uint64_t(texture.width) * texture.height * texture.layers) return false;
    const bool expand = render::expandsR8(texture);
    const auto texel = render::bytesPerTexel(texture.format), sent = expand ? 4 : texel;
    std::vector<std::byte> rows;
    for (const auto& r : regions) {
        const auto most = std::uint32_t(std::max<std::size_t>(1, (std::size_t(4) << 20) / (r.width * sent)));  // Of rows, which go in one piece.
        for (std::uint32_t done = 0; done < r.height;) {
            const auto count = std::min(most, r.height - done);
            rows.resize(std::size_t(count) * r.width * sent);
            for (std::uint32_t y = 0; y < count; ++y) {
                const auto* from = texture.pixels.data() + ((std::size_t(r.layer) * texture.height + r.y + done + y) * texture.width + r.x) * texel;
                auto* to = reinterpret_cast<std::uint8_t*>(rows.data()) + std::size_t(y) * r.width * sent;
                if (!expand) std::memcpy(to, from, r.width * texel);
                else for (std::uint32_t x = 0; x < r.width; ++x, to += 4) to[0] = to[1] = to[2] = from[x], to[3] = 255;
            }
            if (auto sentRows = impl_->device->uploadRegion(target->texture, r.x, r.y + done, r.width, count, rows, r.layer); auto* error = std::get_if<Error>(&sentRows)) return *error;
            impl_->uploadedBytes += rows.size(), ++impl_->partialUploads;
            done += count;
        }
    }
    return true;
}
}
