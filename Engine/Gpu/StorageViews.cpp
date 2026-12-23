// Views of one level and layer, to write from shaders (binding 3) or to draw into, and their cleanup.
#include "Internal.hpp"

namespace haniya::gpu {
using namespace detail;

namespace {

Error staleTex() {
    return Error{ErrorCode::StaleHandle, "texture", "texture handle is stale, foreign or already destroyed"};
}
}  // namespace

void Device::Impl::writeStorageImage(std::uint32_t slot, VkImageView view) {
    VkDescriptorImageInfo image{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.dstBinding = StorageImageBinding;
    w.dstArrayElement = slot;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w.pImageInfo = &image;
    vk.vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
}

VkImageView Device::Impl::createStorageView(VkImage image, Format format, TextureDimension dimension, std::uint32_t mip, std::uint32_t layer) {
    VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
    usage.usage = VK_IMAGE_USAGE_STORAGE_BIT;
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, &usage};
    info.image = image;
    info.viewType = dimension == TextureDimension::Tex3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
    info.format = toVk(format);
    info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, layer, 1};
    VkImageView view = VK_NULL_HANDLE;
    if (vk.vkCreateImageView(device, &info, nullptr, &view) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return view;
}

void Device::Impl::destroyTexture(const TextureObject& object) {
    for (const auto& sv : object.storageViews) {
        if (sv.view)
            vk.vkDestroyImageView(device, sv.view, nullptr);
        freeSlot(StorageImageBinding, sv.slot);
    }
    for (const auto& tv : object.targetViews) vk.vkDestroyImageView(device, tv.view, nullptr);
    if (object.view)
        vk.vkDestroyImageView(device, object.view, nullptr);
    if (object.allocation)
        vmaDestroyImage(allocator, object.image, object.allocation);
    freeSlot(TextureBinding, object.slot);
}

Result<std::uint32_t> Device::storageBindless(TextureHandle h, std::uint32_t mip, std::uint32_t layer) {
    auto& d = *impl_;
    {
        std::shared_lock guard(d.lock);
        auto* t = d.textures.get(h);
        if (!t)
            return staleTex();
        if (!(t->usage & StorageImage) || isDepth(t->format))
            return Error{ErrorCode::InvalidValue, "texture",
                         "texture '" + t->label + "' was not created with StorageImage usage"};
        if (mip >= t->mips)
            return Error{ErrorCode::OutOfRange, "texture",
                         "mip " + std::to_string(mip) + " exceeds texture '" + t->label + "' (" +
                             std::to_string(t->mips) + " mips)"};
        if (layer && t->dimension == TextureDimension::Tex3D)
            return Error{ErrorCode::OutOfRange, "texture", "3D texture '" + t->label + "' is bound whole; choose the slice in the shader"};
        if (layer >= t->layers)
            return Error{ErrorCode::OutOfRange, "texture",
                         "layer " + std::to_string(layer) + " exceeds texture '" + t->label + "' (" +
                             std::to_string(t->layers) + " layers)"};
        for (const auto& sv : t->storageViews)
            if (sv.mip == mip && sv.layer == layer)
                return sv.slot;
    }
    std::unique_lock guard(d.lock);
    auto* t = d.textures.get(h);
    if (!t)
        return staleTex();
    if (!(t->usage & StorageImage) || isDepth(t->format))
        return Error{ErrorCode::InvalidValue, "texture",
                     "texture '" + t->label + "' was not created with StorageImage usage"};
    if (mip >= t->mips || layer >= t->layers)
        return Error{ErrorCode::OutOfRange, "texture", "storage view mip or layer out of range"};
    for (const auto& sv : t->storageViews)
        if (sv.mip == mip && sv.layer == layer)
            return sv.slot;
    const std::uint32_t slot = d.allocateSlot(StorageImageBinding);
    if (slot == NoSlot)
        return Error{ErrorCode::OutOfRange, "texture",
                     "the bindless table is full (" + std::to_string(d.bindlessLimits.storageImages) + " storage images)"};
    VkImageView view = d.createStorageView(t->image, t->format, t->dimension, mip, layer);
    if (!view) {
        d.freeSlot(StorageImageBinding, slot);
        return Error{ErrorCode::GpuFailure, "texture." + t->label, "vkCreateImageView (storage) failed"};
    }
    d.writeStorageImage(slot, view);
    t->storageViews.push_back({mip, layer, view, slot});
    return slot;
}

Result<VkImageView> Device::Impl::targetView(TextureHandle h, std::uint32_t mip, std::uint32_t layer, const std::string& where) {
    {
        std::shared_lock guard(lock);
        const auto* t = textures.get(h);
        if (!t) return Error{ErrorCode::StaleHandle, where, "colour target is stale, foreign or already destroyed"};
        if (mip >= t->mips || layer >= t->layers)
            return Error{ErrorCode::OutOfRange, where, "level " + std::to_string(mip) + " and layer " + std::to_string(layer) + " of texture '" + t->label + "', which has " +
                                                           std::to_string(t->mips) + " and " + std::to_string(t->layers)};
        if (t->mips == 1 && t->layers == 1) return t->view;
        for (const auto& v : t->targetViews)
            if (v.mip == mip && v.layer == layer) return v.view;
    }
    std::unique_lock guard(lock);
    auto* t = textures.get(h);
    if (!t) return Error{ErrorCode::StaleHandle, where, "colour target is stale, foreign or already destroyed"};
    for (const auto& v : t->targetViews)  // Another thread may have made it meanwhile.
        if (v.mip == mip && v.layer == layer) return v.view;
    VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
    usage.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, &usage};
    info.image = t->image;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = toVk(t->format);
    info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, layer, 1};
    StorageView made{mip, layer};
    if (const auto r = vk.vkCreateImageView(device, &info, nullptr, &made.view); r != VK_SUCCESS) return vkError(where, "vkCreateImageView", r);
    t->targetViews.push_back(made);
    return made.view;
}
}  // namespace haniya::gpu
