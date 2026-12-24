// Buffers, textures, samplers and their bindless slots: creation, destruction and direct access.
#include "Internal.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace haniya::gpu {
using namespace detail;

Result<BufferHandle> Device::createBuffer(const BufferDesc& desc, std::span<const std::byte> initial) {
    auto& d = *impl_;
    if (desc.size == 0)
        return Error{ErrorCode::OutOfRange, "buffer.size", "buffer '" + desc.label + "' has size 0"};
    // Storage descriptors expose the complete allocation to shader length queries.
    if ((desc.usage & Storage) && desc.size > d.limits.maxStorageBufferRange)
        return Error{ErrorCode::OutOfRange, "buffer.size", "storage buffer '" + desc.label +
                     "' exceeds maxStorageBufferRange (" + std::to_string(d.limits.maxStorageBufferRange) + " bytes)"};
    if (initial.size() > desc.size)
        return Error{ErrorCode::OutOfRange, "buffer.initial",
                     "initial data (" + std::to_string(initial.size()) + " bytes) exceeds buffer '" + desc.label + "' (" + std::to_string(desc.size) + ")"};
    if (desc.usage == 0)
        return Error{ErrorCode::InvalidValue, "buffer.usage", "buffer '" + desc.label + "' has no usage"};
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = desc.size;
    info.usage = desc.native;
    if (desc.usage & Vertex) info.usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (desc.usage & Index) info.usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (desc.usage & Uniform) info.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (desc.usage & Storage) info.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if (desc.usage & TransferSource) info.usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (desc.usage & TransferDestination) info.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (desc.usage & Indirect) info.usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    if (desc.memory == Memory::Device)
        info.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;  // the upload ring writes device buffers
    info.sharingMode = d.sharing(true, info.queueFamilyIndexCount, info.pQueueFamilyIndices);
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    if (desc.memory == Memory::Upload)
        alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    else if (desc.memory == Memory::Readback)
        alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    BufferObject object;
    object.size = desc.size;
    object.memory = desc.memory;
    object.usage = desc.usage;
    object.label = desc.label;
    VmaAllocationInfo allocated{};
    const auto create = [&] { return vmaCreateBuffer(d.allocator, &info, &alloc, &object.buffer, &object.allocation, &allocated); };
    VkResult r = create();
    if (r != VK_SUCCESS) d.collectAll(), r = create();
    if (r != VK_SUCCESS)
        return vkError("buffer." + desc.label, "vmaCreateBuffer", r);
    object.mapped = allocated.pMappedData;
    if (object.mapped && !initial.empty()) {
        std::memcpy(object.mapped, initial.data(), initial.size());
        vmaFlushAllocation(d.allocator, object.allocation, 0, VK_WHOLE_SIZE);
    }
    std::unique_lock guard(d.lock);
    if (desc.usage & Storage) {
        object.slot = d.allocateSlot(BufferBinding);
        if (object.slot == NoSlot) {
            vmaDestroyBuffer(d.allocator, object.buffer, object.allocation);
            return Error{ErrorCode::OutOfRange, "buffer." + desc.label,
                         "the bindless table is full (" + std::to_string(d.bindlessLimits.buffers) + " storage buffers)"};
        }
        d.writeBuffer(object.slot, object.buffer, object.size);
    }
    auto handle = d.buffers.add<BufferHandle>(std::move(object));
    if (!initial.empty() && desc.memory == Memory::Device) {
        auto landed = d.uploadBuffer(*d.buffers.get(handle), initial, 0);
        if (auto* error = std::get_if<Error>(&landed)) {
            Error e = *error;
            auto taken = d.buffers.take(handle);
            d.defer(*taken, [&d, b = *taken] {
                vmaDestroyBuffer(d.allocator, b.buffer, b.allocation);
                d.freeSlot(BufferBinding, b.slot);
            });
            return e;
        }
    }
    return handle;
}

Result<TextureHandle> Device::createTexture(const TextureDesc& desc) {
    auto& d = *impl_;
    auto where = "texture." + desc.label;
    const bool volume = desc.dimension == TextureDimension::Tex3D;
    const auto side = desc.dimension == TextureDimension::Cube ? d.limits.maxImageDimensionCube : volume ? d.limits.maxImageDimension3D : d.limits.maxImageDimension2D;
    if (desc.width == 0 || desc.height == 0 || desc.width > side || desc.height > side)
        return Error{ErrorCode::OutOfRange, "texture.size", "texture '" + desc.label + "' must be 1.." + std::to_string(side) +
                                                                " pixels on each side on " + d.adapter.name};
    std::uint32_t maxMips = std::bit_width(std::max({desc.width, desc.height, volume ? desc.layers : 1u}));
    if (desc.mips == 0 || desc.mips > maxMips)
        return Error{ErrorCode::OutOfRange, where, "texture '" + desc.label + "' needs 1.." + std::to_string(maxMips) + " mip levels"};
    bool depth = isDepth(desc.format);
    if (depth && (desc.usage & RenderTarget))
        return Error{ErrorCode::InvalidValue, "texture.usage", "depth texture '" + desc.label + "' cannot be a colour render target"};
    if (!depth && (desc.usage & DepthTarget))
        return Error{ErrorCode::InvalidValue, "texture.usage", "colour texture '" + desc.label + "' cannot be a depth target"};
    if (desc.dimension == TextureDimension::Tex2D && desc.layers != 1)
        return Error{ErrorCode::InvalidValue, where, "2D texture '" + desc.label + "' must have layers = 1"};
    if (desc.dimension == TextureDimension::Cube && (desc.layers != 6 || desc.width != desc.height))
        return Error{ErrorCode::InvalidValue, where, "cube texture '" + desc.label + "' must be square with 6 layers"};
    if (desc.dimension == TextureDimension::Tex2DArray && (desc.layers == 0 || desc.layers > d.limits.maxImageArrayLayers))
        return Error{ErrorCode::OutOfRange, where, "texture array '" + desc.label + "' layers out of range"};
    if (volume && (desc.layers == 0 || desc.layers > side))
        return Error{ErrorCode::OutOfRange, where, "3D texture '" + desc.label + "' depth out of range"};
    if (volume && (depth || (desc.usage & RenderTarget)))
        return Error{ErrorCode::InvalidValue, "texture.usage", "3D texture '" + desc.label + "' can only be sampled, copied or written as a storage image"};
    if (((desc.usage & DepthTarget) || desc.samples > 1) && (desc.layers != 1 || desc.mips != 1))
        return Error{ErrorCode::InvalidValue, "texture.usage", "depth or multisampled target '" + desc.label + "' must have one layer and one mip level"};
    if (!std::has_single_bit(desc.samples) || !(d.adapter.sampleCounts & desc.samples))
        return Error{ErrorCode::GpuFeature, "texture.samples", "texture '" + desc.label + "' asks for " + std::to_string(desc.samples) +
                                                                   " samples; " + d.adapter.name + " has " + sampleCountText(d.adapter.sampleCounts)};
    if (desc.samples > 1 && (desc.usage & ~(RenderTarget | DepthTarget)))
        return Error{ErrorCode::InvalidValue, "texture.usage", "multisampled texture '" + desc.label + "' can only be a render or depth target"};
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    if (desc.dimension == TextureDimension::Cube)
        info.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    info.imageType = volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    info.format = toVk(desc.format);
    info.extent = {desc.width, desc.height, volume ? desc.layers : 1u};
    info.mipLevels = desc.mips;
    info.arrayLayers = volume ? 1u : desc.layers;
    info.samples = static_cast<VkSampleCountFlagBits>(desc.samples);
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    VkFormatFeatureFlags need = 0;
    if (desc.usage & RenderTarget) { info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT; need |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT; }
    if (desc.usage & DepthTarget) { info.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT; need |= VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT; }
    if (desc.usage & Sampled) { info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT; need |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT; }
    if (desc.usage & CopySource) { info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT; need |= VK_FORMAT_FEATURE_TRANSFER_SRC_BIT; }
    if (desc.usage & CopyDestination) { info.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT; need |= VK_FORMAT_FEATURE_TRANSFER_DST_BIT; }
    if (desc.usage & StorageImage) { info.usage |= VK_IMAGE_USAGE_STORAGE_BIT; need |= VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT; }
    if (info.usage == 0)
        return Error{ErrorCode::InvalidValue, "texture.usage", "texture '" + desc.label + "' has no usage"};
    VkFormatProperties formatProps;
    d.instance->vki.vkGetPhysicalDeviceFormatProperties(d.physical, info.format, &formatProps);
    if ((formatProps.optimalTilingFeatures & need) != need)
        return Error{ErrorCode::GpuFeature, where, std::string(formatName(desc.format)) + " does not support the requested usage on " + d.adapter.name};
    info.sharingMode = d.sharing((desc.usage & CopyDestination) != 0, info.queueFamilyIndexCount, info.pQueueFamilyIndices);
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    TextureObject object;
    object.format = desc.format;
    object.dimension = desc.dimension;
    object.width = desc.width;
    object.height = desc.height;
    object.mips = desc.mips;
    object.layers = desc.layers;
    object.samples = desc.samples;
    object.usage = desc.usage;
    object.label = desc.label;
    const auto create = [&] { return vmaCreateImage(d.allocator, &info, &alloc, &object.image, &object.allocation, nullptr); };
    VkResult r = create();
    if (r != VK_SUCCESS) d.collectAll(), r = create();
    if (r != VK_SUCCESS)
        return vkError(where, "vmaCreateImage", r);
    // Transfer-only images are valid copy sources but cannot have a Vulkan image view.
    if (desc.usage & (Sampled | RenderTarget | DepthTarget | StorageImage))
        object.view = d.createView(object.image, desc.format, desc.mips, desc.dimension, desc.layers, desc.usage);
    std::unique_lock guard(d.lock);
    if (desc.usage & Sampled) {
        object.slot = d.allocateSlot(TextureBinding);
        if (object.slot == NoSlot) {
            d.vk.vkDestroyImageView(d.device, object.view, nullptr);
            vmaDestroyImage(d.allocator, object.image, object.allocation);
            return Error{ErrorCode::OutOfRange, where, "the bindless table is full (" + std::to_string(d.bindlessLimits.textures) + " textures)"};
        }
        d.writeTexture(object.slot, object.view);
    }
    return d.textures.add<TextureHandle>(std::move(object));
}

Result<SamplerHandle> Device::createSampler(const SamplerDesc& desc) {
    auto& d = *impl_;
    auto where = "sampler." + desc.label;
    if (!(desc.anisotropy >= 1.0f) || !std::isfinite(desc.anisotropy))
        return Error{ErrorCode::OutOfRange, where, "anisotropy must be a finite value of at least 1"};
    VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.minFilter = desc.filter == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    info.magFilter = desc.magFilter.value_or(desc.filter) == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    info.mipmapMode = desc.mipFilter == Filter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    const auto mode = [](AddressMode a) {
        return a == AddressMode::Repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT
             : a == AddressMode::Mirror ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT
                                        : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    };
    info.addressModeU = info.addressModeW = mode(desc.address);
    info.addressModeV = mode(desc.addressV.value_or(desc.address));
    float anisotropy = std::min(desc.anisotropy, d.maxAnisotropy);
    info.anisotropyEnable = anisotropy > 1.0f;
    info.maxAnisotropy = anisotropy;
    info.maxLod = VK_LOD_CLAMP_NONE;
    SamplerObject object;
    if (VkResult r = d.vk.vkCreateSampler(d.device, &info, nullptr, &object.sampler); r != VK_SUCCESS)
        return vkError(where, "vkCreateSampler", r);
    std::unique_lock guard(d.lock);
    object.slot = d.allocateSlot(SamplerBinding);
    if (object.slot == NoSlot) {
        d.vk.vkDestroySampler(d.device, object.sampler, nullptr);
        return Error{ErrorCode::OutOfRange, where, "the bindless table is full (" + std::to_string(d.bindlessLimits.samplers) + " samplers)"};
    }
    d.writeSampler(object.slot, object.sampler);
    return d.samplers.add<SamplerHandle>(std::move(object));
}

std::optional<Error> Device::destroy(BufferHandle h) {
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    if (!d.buffers.get(h))
        return stale("buffer", "buffer");
    if (d.batch.open)
        if (auto flushed = d.flushBatch(); std::holds_alternative<Error>(flushed))
            return std::get<Error>(flushed);
    d.releaseBuffer(h);
    d.collect();
    return std::nullopt;
}

void Device::Impl::releaseBuffer(BufferHandle h) {
    auto b = *buffers.take(h);
    defer(b, [this, b] {
        vmaDestroyBuffer(allocator, b.buffer, b.allocation);
        freeSlot(BufferBinding, b.slot);
    });
}

std::optional<Error> Device::destroy(TextureHandle h) {
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    TextureObject* t = d.textures.get(h);
    if (!t)
        return stale("texture", "texture");
    if (!t->allocation)
        return Error{ErrorCode::InvalidValue, "texture", "swapchain images belong to their swapchain"};
    if (d.batch.open)
        if (auto flushed = d.flushBatch(); std::holds_alternative<Error>(flushed))
            return std::get<Error>(flushed);
    auto object = *d.textures.take(h);
    d.defer(object, [&d, object] { d.destroyTexture(object); });
    d.collect();
    return std::nullopt;
}

std::optional<Error> Device::destroy(SamplerHandle h) {
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    auto object = d.samplers.take(h);
    if (!object)
        return stale("sampler", "sampler");
    d.defer(*object, [&d, s = *object] {
        d.vk.vkDestroySampler(d.device, s.sampler, nullptr);
        d.freeSlot(SamplerBinding, s.slot);
    });
    d.collect();
    return std::nullopt;
}

Result<TextureDesc> Device::describe(TextureHandle h) const {
    std::shared_lock guard(impl_->lock);
    auto* t = impl_->textures.get(h);
    if (!t)
        return stale("texture", "texture");
    return TextureDesc{t->width, t->height, t->format, t->usage, t->label, t->mips, t->dimension, t->layers, t->samples};
}

Result<std::uint32_t> Device::bindless(TextureHandle h) const {
    std::shared_lock guard(impl_->lock);
    auto* t = impl_->textures.get(h);
    if (!t)
        return stale("texture", "texture");
    if (t->slot == NoSlot)
        return Error{ErrorCode::InvalidValue, "texture", "texture '" + t->label + "' was not created with Sampled usage"};
    return t->slot;
}

Result<std::uint32_t> Device::bindless(SamplerHandle h) const {
    std::shared_lock guard(impl_->lock);
    auto* s = impl_->samplers.get(h);
    if (!s)
        return stale("sampler", "sampler");
    return s->slot;
}

Result<std::uint32_t> Device::bindless(BufferHandle h) const {
    std::shared_lock guard(impl_->lock);
    auto* b = impl_->buffers.get(h);
    if (!b)
        return stale("buffer", "buffer");
    if (b->slot == NoSlot)
        return Error{ErrorCode::InvalidValue, "buffer", "buffer '" + b->label + "' was not created with Storage usage"};
    return b->slot;
}

namespace {
Timeline pendingFor(const Tracking& t) {
    Timeline values = t.lastUse;
    if (t.ready.value)
        values[t.ready.slot] = std::max(values[t.ready.slot], t.ready.value);
    return values;
}
}

std::optional<Error> Device::write(BufferHandle h, std::span<const std::byte> bytes, std::uint64_t offset) {
    auto& d = *impl_;
    Timeline pending;
    {
        std::shared_lock guard(d.lock);
        BufferObject* b = d.buffers.get(h);
        if (!b)
            return stale("buffer", "buffer");
        if (b->memory != Memory::Upload || !b->mapped)
            return Error{ErrorCode::InvalidValue, "buffer", "only Upload buffers can be written directly; use upload for device buffers"};
        if (offset > b->size || bytes.size() > b->size - offset)
            return Error{ErrorCode::OutOfRange, "buffer",
                         "write of " + std::to_string(bytes.size()) + " bytes at " + std::to_string(offset) + " exceeds " + std::to_string(b->size)};
        pending = pendingFor(*b);
    }
    if (auto e = d.waitFor(pending))
        return e;
    std::shared_lock guard(d.lock);
    BufferObject* b = d.buffers.get(h);
    if (!b)
        return stale("buffer", "buffer");
    std::memcpy(static_cast<std::byte*>(b->mapped) + offset, bytes.data(), bytes.size());
    vmaFlushAllocation(d.allocator, b->allocation, offset, bytes.size());
    return std::nullopt;
}

Result<std::vector<std::byte>> Device::read(BufferHandle h) {
    auto& d = *impl_;
    Timeline pending;
    {
        std::unique_lock guard(d.lock);
        BufferObject* b = d.buffers.get(h);
        if (!b)
            return stale("buffer", "buffer");
        if (!b->mapped)
            return Error{ErrorCode::InvalidValue, "buffer", "only Upload and Readback buffers can be read directly"};
        pending = pendingFor(*b);
    }
    if (auto e = d.waitFor(pending))
        return *e;
    std::shared_lock guard(d.lock);
    BufferObject* b = d.buffers.get(h);
    if (!b)
        return stale("buffer", "buffer");
    if (auto r = vmaInvalidateAllocation(d.allocator, b->allocation, 0, VK_WHOLE_SIZE); r != VK_SUCCESS)
        return vkError("buffer", "vmaInvalidateAllocation", r);
    std::vector<std::byte> out(b->size);
    std::memcpy(out.data(), b->mapped, b->size);
    return out;
}
}
