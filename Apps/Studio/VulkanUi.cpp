#include "VulkanUi.hpp"

#include "Internal.hpp"
#include <haniya/platform/Window.hpp>

#include <SDL3/SDL.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include <array>
#include <stdexcept>
#include <vector>

// This private bridge is built only with the Vulkan UI backend. No UI types
// or platform Vulkan handles are part of the public RHI.
namespace haniya::gpu::detail {
struct NativeAccess {
    static Device::Impl& device(Device& owner) { return *owner.impl_; }
    static CommandList::Impl* commands(CommandList& list) { return list.impl_.get(); }
};
}

namespace haniya::studio {
namespace {
// Same bound as Swapchain::Impl::frames. acquire() waits for the frame being
// recycled, protecting both these descriptors and ImGui's vertex/index ring.
constexpr unsigned frames = 2;
constexpr unsigned imagesPerFrame = 128;

void checkVk(VkResult result) {
    if (result < 0)
        throw std::runtime_error(std::string("ImGui Vulkan: ") + gpu::detail::resultName(result));
}

void processEvent(const void* event, void* user) {
    auto* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(user));
    ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(event));
    ImGui::SetCurrentContext(previous);
}
}

struct VulkanUi::Impl {
    platform::Window& window;
    gpu::Device& device;
    gpu::Device::Impl& gpuDevice;
    VkFormat format;
    ImGuiContext* context = nullptr;
    VkSampler sampler = VK_NULL_HANDLE;
    bool attached = false;
    bool started = false;
    float scale = 0.0f;
    ImGuiStyle baseStyle;

    struct Image {
        gpu::TextureHandle handle;
        VkDescriptorSet set;
    };
    std::array<std::vector<Image>, frames> images;
    unsigned frame = 0;

    Impl(platform::Window& w, gpu::Device& d, gpu::Format f)
        : window(w), device(d), gpuDevice(gpu::detail::NativeAccess::device(d)), format(gpu::detail::toVk(f)) {}

    ~Impl() {
        if (!context)
            return;
        if (attached)
            window.setNativeEventHook(nullptr);
        ImGui::SetCurrentContext(context);
        if (ImGui::GetIO().BackendRendererUserData) {
            (void)device.waitIdle();
            for (auto& slot : images)
                for (auto& image : slot)
                    ImGui_ImplVulkan_RemoveTexture(image.set);
            ImGui_ImplVulkan_Shutdown();
        }
        if (sampler)
            gpuDevice.vk.vkDestroySampler(gpuDevice.device, sampler, nullptr);
        if (ImGui::GetIO().BackendPlatformUserData)
            ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext(context);
    }
};

VulkanUi::VulkanUi(platform::Window& window, gpu::Device& device, gpu::Format swapchainFormat)
    : impl_(std::make_unique<Impl>(window, device, swapchainFormat)) {
    auto& s = *impl_;
    auto& d = s.gpuDevice;
    if (ImGui::GetCurrentContext())
        throw std::logic_error("VulkanUi requires its own ImGui context");
    IMGUI_CHECKVERSION();
    s.context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    // Rasterize at 2x; adjust logical size independently of SDL framebuffer density.
    ImFontConfig font;
    font.SizePixels = 26.0f;
    io.Fonts->AddFontDefault(&font);
    if (!ImGui_ImplSDL3_InitForVulkan(static_cast<SDL_Window*>(window.native())))
        throw std::runtime_error(SDL_GetError());

    auto load = [](const char* name, void* user) {
        auto& deviceState = *static_cast<gpu::Device::Impl*>(user);
        return deviceState.instance->gipa(deviceState.instance->instance, name);
    };
    if (!ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_3, load, &d))
        throw std::runtime_error("Failed to load ImGui Vulkan functions");

    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    checkVk(d.vk.vkCreateSampler(d.device, &sampler, nullptr, &s.sampler));

    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = VK_API_VERSION_1_3;
    info.Instance = d.instance->instance;
    info.PhysicalDevice = d.physical;
    info.Device = d.device;
    info.QueueFamily = d.queues[0].family;
    info.Queue = d.queues[0].queue;
    info.MinImageCount = info.ImageCount = frames;
    info.DescriptorPoolSize = frames * imagesPerFrame + IMGUI_IMPL_VULKAN_MINIMUM_IMAGE_SAMPLER_POOL_SIZE;
    info.UseDynamicRendering = true;
    info.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &s.format;
    info.CheckVkResultFn = checkVk;
    if (!ImGui_ImplVulkan_Init(&info))
        throw std::runtime_error("Failed to initialize ImGui Vulkan renderer");
    window.setNativeEventHook(processEvent, s.context);
    s.attached = true;
}

VulkanUi::~VulkanUi() = default;

void VulkanUi::begin() {
    auto& s = *impl_;
    if (s.started)
        throw std::logic_error("VulkanUi::begin without previous draw");
    ImGui::SetCurrentContext(s.context);
    auto& slot = s.images[s.frame];
    for (auto& image : slot)
        ImGui_ImplVulkan_RemoveTexture(image.set);
    slot.clear();
    {
        // First NewFrame uploads the font atlas directly to the graphics queue.
        std::unique_lock guard(s.gpuDevice.lock);
        ImGui_ImplVulkan_NewFrame();
    }
    ImGui_ImplSDL3_NewFrame();
    auto* window = static_cast<SDL_Window*>(s.window.native());
    const float density = SDL_GetWindowPixelDensity(window);
    const float display = SDL_GetWindowDisplayScale(window);
    const float scale = density > 0 && display > 0 ? display / density : 1.0f;
    if (scale != s.scale) {
        // ScaleAllSizes rounds to pixels; scaling back and forth would shrink the style.
        auto& style = ImGui::GetStyle();
        if (s.scale == 0.0f)
            s.baseStyle = style;
        style = s.baseStyle;
        style.ScaleAllSizes(scale);
        s.scale = scale;
    }
    ImGui::GetIO().FontGlobalScale = scale * 0.5f;
    ImGui::NewFrame();
    s.started = true;
}

ImTextureID VulkanUi::texture(gpu::TextureHandle sampledImage) {
    auto& s = *impl_;
    if (!s.started)
        throw std::logic_error("VulkanUi::texture outside a frame");
    auto& slot = s.images[s.frame];
    for (auto& image : slot)
        if (image.handle.index == sampledImage.index && image.handle.generation == sampledImage.generation)
            return (ImTextureID)image.set;
    if (slot.size() >= imagesPerFrame)
        throw std::length_error("Too many ImGui textures in one frame");
    std::shared_lock guard(s.gpuDevice.lock);
    auto* t = s.gpuDevice.textures.get(sampledImage);
    if (!t || !(t->usage & gpu::Sampled) || !t->view)
        throw std::invalid_argument("Expected a live sampled texture");
    auto set = ImGui_ImplVulkan_AddTexture(s.sampler, t->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    slot.push_back({sampledImage, set});
    return (ImTextureID)set;
}

void VulkanUi::draw(gpu::CommandList& list, gpu::TextureHandle swapchainImage) {
    auto& s = *impl_;
    auto* commands = gpu::detail::NativeAccess::commands(list);
    if (!s.started || !commands || commands->device != &s.gpuDevice)
        throw std::logic_error("VulkanUi::draw requires an active frame and matching command list");
    ImGui::SetCurrentContext(s.context);
    ImGui::Render();
    s.started = false;
    // use() tracks the generation, upload waits and the color-write -> sampled-read transition.
    for (auto& image : s.images[s.frame])
        list.use(image.handle);
    gpu::RenderPass pass;
    pass.colors.push_back({swapchainImage, std::array{0.025f, 0.025f, 0.025f, 1.0f}});
    list.beginPass(pass);
    if (commands->error)
        return; // present reports the latched command error
    if (gpu::detail::toVk(commands->passColors.front()) != s.format) {
        list.endPass();
        throw std::invalid_argument("Swapchain format changed; recreate VulkanUi");
    }
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commands->cmd);
    list.endPass();
    s.frame = (s.frame + 1) % frames;
}
}
