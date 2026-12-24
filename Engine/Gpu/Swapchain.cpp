// Presentation to platform windows for haniya_gpu's Vulkan back end.
#include "Internal.hpp"
#include "Profile.hpp"

#include <haniya/platform/Window.hpp>

#include <SDL3/SDL_video.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>

namespace haniya::gpu {
using namespace detail;

struct Swapchain::Impl {
    Device::Impl* device = nullptr;
    platform::Window* window = nullptr;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    bool vsync = true;
    Format format = Format::BGRA8Unorm;
    VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    std::uint32_t width = 0, height = 0;
    std::vector<TextureHandle> images;
    std::vector<VkSemaphore> finished;  // one per image: presentation waits on it
    static constexpr std::uint32_t frames = 2;
    VkSemaphore acquired[frames]{};
    QueueValue frameDone[frames]{};  // graphics timeline value of each frame slot's submission
    std::uint32_t frame = 0;
    std::optional<std::uint32_t> current;
    bool stale = false;

    std::optional<Error> build();
    void destroyImages();  // with the device lock held exclusively and the GPU idle
    ~Impl();
};

void Swapchain::Impl::destroyImages() {
    auto& d = *device;
    for (auto h : images)
        if (auto object = d.textures.take(h))
            d.vk.vkDestroyImageView(d.device, object->view, nullptr);
    images.clear();
    for (auto s : finished)
        d.vk.vkDestroySemaphore(d.device, s, nullptr);
    finished.clear();
}

std::optional<Error> Swapchain::Impl::build() {
    auto& d = *device;
    auto& vki = d.instance->vki;
    std::unique_lock guard(d.lock);
    d.vk.vkDeviceWaitIdle(d.device);
    VkSurfaceCapabilitiesKHR caps;
    if (VkResult r = vki.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(d.physical, surface, &caps); r != VK_SUCCESS)
        return vkError("swapchain", "vkGetPhysicalDeviceSurfaceCapabilitiesKHR", r);
    width = caps.currentExtent.width != UINT32_MAX ? caps.currentExtent.width : window->pixelWidth();
    height = caps.currentExtent.height != UINT32_MAX ? caps.currentExtent.height : window->pixelHeight();
    width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
    height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
    if (width == 0 || height == 0)
        return std::nullopt;  // minimised; acquire reports an empty frame
    std::uint32_t count = 0;
    vki.vkGetPhysicalDeviceSurfacePresentModesKHR(d.physical, surface, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vki.vkGetPhysicalDeviceSurfacePresentModesKHR(d.physical, surface, &count, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync)
        for (VkPresentModeKHR m : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::ranges::find(modes, m) != modes.end()) {
                mode = m;
                break;
            }
    std::uint32_t imageCount = std::max(caps.minImageCount + 1, 3u);
    if (caps.maxImageCount)
        imageCount = std::min(imageCount, caps.maxImageCount);
    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = surface;
    info.minImageCount = imageCount;
    info.imageFormat = toVk(format);
    info.imageColorSpace = colorSpace;
    info.imageExtent = {width, height};
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = mode;
    info.clipped = VK_TRUE;
    info.oldSwapchain = swapchain;
    VkSwapchainKHR created;
    if (VkResult r = d.vk.vkCreateSwapchainKHR(d.device, &info, nullptr, &created); r != VK_SUCCESS)
        return vkError("swapchain", "vkCreateSwapchainKHR", r);
    destroyImages();
    if (swapchain)
        d.vk.vkDestroySwapchainKHR(d.device, swapchain, nullptr);
    swapchain = created;
    d.vk.vkGetSwapchainImagesKHR(d.device, swapchain, &count, nullptr);
    std::vector<VkImage> vkImages(count);
    d.vk.vkGetSwapchainImagesKHR(d.device, swapchain, &count, vkImages.data());
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (VkImage image : vkImages) {
        TextureObject t;
        t.image = image;
        t.view = d.createView(image, format, 1);
        t.format = format;
        t.width = width;
        t.height = height;
        t.usage = RenderTarget | CopySource;
        t.label = "swapchain";
        images.push_back(d.textures.add<TextureHandle>(std::move(t)));
        VkSemaphore s;
        d.vk.vkCreateSemaphore(d.device, &semaphore, nullptr, &s);
        finished.push_back(s);
    }
    stale = false;
    return std::nullopt;
}

Swapchain::Impl::~Impl() {
    if (!device)
        return;
    auto& d = *device;
    auto& vki = d.instance->vki;
    std::unique_lock guard(d.lock);
    d.vk.vkDeviceWaitIdle(d.device);
    d.collect(true);
    destroyImages();
    for (auto s : acquired)
        if (s)
            d.vk.vkDestroySemaphore(d.device, s, nullptr);
    if (swapchain)
        d.vk.vkDestroySwapchainKHR(d.device, swapchain, nullptr);
    if (surface)
        vki.vkDestroySurfaceKHR(d.instance->instance, surface, nullptr);
}

Result<std::unique_ptr<Swapchain>> Device::createSwapchain(platform::Window& window, bool vsync, SwapchainColour colour) {
    if (!impl_->instance->presentation)
        return Error{ErrorCode::InvalidValue, "swapchain", "the instance was created without presentation"};
    if (!(SDL_GetWindowFlags(static_cast<SDL_Window*>(window.native())) & SDL_WINDOW_VULKAN))
        return Error{ErrorCode::InvalidValue, "swapchain", "a Vulkan window is required"};
    auto& vki = impl_->instance->vki;
    auto impl = std::make_unique<Swapchain::Impl>();
    impl->device = impl_.get();
    impl->window = &window;
    impl->vsync = vsync;
    if (!SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(window.native()), impl_->instance->instance, nullptr, &impl->surface))
        return Error{ErrorCode::GpuUnavailable, "swapchain", std::string("SDL_Vulkan_CreateSurface: ") + SDL_GetError()};
    VkBool32 supported = VK_FALSE;
    vki.vkGetPhysicalDeviceSurfaceSupportKHR(impl_->physical, impl_->queues[0].family, impl->surface, &supported);
    if (!supported)
        return Error{ErrorCode::GpuFeature, "swapchain", impl_->adapter.name + " cannot present to this window"};
    std::uint32_t count = 0;
    vki.vkGetPhysicalDeviceSurfaceFormatsKHR(impl_->physical, impl->surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vki.vkGetPhysicalDeviceSurfaceFormatsKHR(impl_->physical, impl->surface, &count, formats.data());
    bool found = false;
    std::array wanted{VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
    if (colour == SwapchainColour::Shown) std::ranges::rotate(wanted, wanted.begin() + 2);
    for (VkFormat want : wanted)
        for (auto& f : formats)
            if (!found && f.format == want && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                impl->format = *fromVk(want);
                impl->colorSpace = f.colorSpace;
                found = true;
            }
    if (!found)
        return Error{ErrorCode::GpuFeature, "swapchain", "the surface offers no 8-bit sRGB format"};
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto& s : impl->acquired)
        impl_->vk.vkCreateSemaphore(impl_->device, &semaphore, nullptr, &s);
    if (auto error = impl->build())
        return *error;
    return std::unique_ptr<Swapchain>(new Swapchain(std::move(impl)));
}

Swapchain::Swapchain(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Swapchain::~Swapchain() = default;
Format Swapchain::format() const noexcept { return impl_->format; }
std::uint32_t Swapchain::width() const noexcept { return impl_->width; }
std::uint32_t Swapchain::height() const noexcept { return impl_->height; }
bool Swapchain::vsync() const noexcept { return impl_->vsync; }
void Swapchain::setVsync(bool enabled) noexcept {
    if (impl_->vsync == enabled) return;
    impl_->vsync = enabled;
    impl_->stale = true;
}

Result<TextureHandle> Swapchain::acquire() {
    auto& s = *impl_;
    auto& d = *s.device;
    if (s.current)
        return Error{ErrorCode::InvalidValue, "swapchain", "acquire called twice without present"};
    std::uint32_t w = s.window->pixelWidth(), h = s.window->pixelHeight();
    if (s.window->minimized() || w == 0 || h == 0)
        return TextureHandle{};
    if (s.stale || s.images.empty() || w != s.width || h != s.height)
        if (auto error = s.build())
            return *error;
    if (s.images.empty())
        return TextureHandle{};
    Timeline previous{};
    previous[s.frameDone[s.frame].slot] = s.frameDone[s.frame].value;
    if (auto e = d.waitFor(previous))
        return *e;
    std::uint32_t index = 0;
    VkResult r = d.vk.vkAcquireNextImageKHR(d.device, s.swapchain, UINT64_MAX, s.acquired[s.frame], VK_NULL_HANDLE, &index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        s.stale = true;
        return TextureHandle{};
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
        return vkError("swapchain", "vkAcquireNextImageKHR", r);
    if (r == VK_SUBOPTIMAL_KHR)
        s.stale = true;
    s.current = index;
    // The previous contents are discarded: the frame starts from UNDEFINED.
    std::unique_lock guard(d.lock);
    if (TextureObject* t = d.textures.get(s.images[index]))
        t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return s.images[index];
}

std::optional<Error> Swapchain::present(CommandList&& list, Ticket* completion) {
    HANIYA_ZONE("gpu.present");
    if (completion) *completion = {};
    auto& s = *impl_;
    auto& d = *s.device;
    auto owned = std::move(list.impl_);
    if (!owned)
        return Error{ErrorCode::InvalidValue, "swapchain", "command list was already submitted"};
    if (!s.current)
        return Error{ErrorCode::InvalidValue, "swapchain", "present without a successful acquire"};
    std::uint32_t index = *s.current;
    s.current.reset();
    if (owned->device != &d)
        owned->fail(Error{ErrorCode::ForeignHandle, "swapchain", "command list belongs to another device"});
    else if (owned->queue != Queue::Graphics)
        owned->fail(Error{ErrorCode::InvalidValue, "swapchain", "frames are presented from graphics lists"});
    if (!owned->error && !owned->inPass) {
        std::shared_lock guard(d.lock);
        if (TextureObject* t = d.textures.get(s.images[index]))
            if (owned->reference(Kind::Texture, s.images[index].index, s.images[index].generation, "swapchain"))
                owned->transition(s.images[index], *t, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    wait.semaphore = s.acquired[s.frame];
    wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    signal.semaphore = s.finished[index];
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    Device::Impl::SubmitExtras extras;
    extras.waits.push_back(wait);
    extras.signals.push_back(signal);
    std::vector<std::unique_ptr<CommandList::Impl>> lists;
    lists.push_back(std::move(owned));
    auto submitted = d.submitLists(lists, extras);
    std::unique_lock guard(d.lock);
    if (auto* error = std::get_if<Error>(&submitted)) {
        // Keep the frame slot usable: consume the acquire semaphore with an empty submission that
        // also advances the timeline, so the next acquire neither deadlocks nor reuses a pending semaphore.
        Error failure = *error;
        if (d.batch.open)
            (void)d.flushBatch();
        auto& q = d.queues[0];
        VkSemaphoreSubmitInfo advance{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, q.timeline, q.submitted + 1,
                                      VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0};
        VkSubmitInfo2 empty{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        empty.waitSemaphoreInfoCount = 1;
        empty.pWaitSemaphoreInfos = &wait;
        empty.signalSemaphoreInfoCount = 1;
        empty.pSignalSemaphoreInfos = &advance;
        if (d.vk.vkQueueSubmit2(q.queue, 1, &empty, VK_NULL_HANDLE) == VK_SUCCESS)
            s.frameDone[s.frame] = {0, ++q.submitted};
        s.stale = true;
        return failure;
    }
    s.frameDone[s.frame] = std::get<QueueValue>(submitted);
    if (completion) *completion = d.ticket(s.frameDone[s.frame]);
    VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &s.finished[index];
    info.swapchainCount = 1;
    info.pSwapchains = &s.swapchain;
    info.pImageIndices = &index;
    VkResult r = d.vk.vkQueuePresentKHR(d.queues[0].queue, &info);
    s.frame = (s.frame + 1) % Swapchain::Impl::frames;
    HANIYA_FRAME();
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
        s.stale = true;
        return std::nullopt;
    }
    if (r != VK_SUCCESS)
        return vkError("swapchain", "vkQueuePresentKHR", r);
    return std::nullopt;
}
}
