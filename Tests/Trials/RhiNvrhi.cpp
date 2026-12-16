// The trial workload on NVRHI's Vulkan back end. The instance and device are created here with the
// same Vulkan 1.3 features haniya_gpu enables; only the code between the markers is compared.
#include "RhiTrial.hpp"

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#define VK_NO_PROTOTYPES
#define VULKAN_HPP_DISPATCH_LOADER_DYNAMIC 1
#include <nvrhi/vulkan.h>
#include <vulkan/vulkan.hpp>

// NVRHI's Vulkan back end uses vulkan.hpp's default dispatcher; the application provides its storage.
VULKAN_HPP_DEFAULT_DISPATCH_LOADER_DYNAMIC_STORAGE

#include <chrono>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace {
using Clock = std::chrono::steady_clock;
double ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

struct Messages : nvrhi::IMessageCallback {
    void message(nvrhi::MessageSeverity severity, const char* text) override {
        if (severity >= nvrhi::MessageSeverity::Warning)
            std::cerr << "nvrhi: " << text << "\n";
        if (severity >= nvrhi::MessageSeverity::Error)
            throw std::runtime_error(std::string("nvrhi: ") + text);
    }
};

void check(VkResult r, const char* what) {
    if (r != VK_SUCCESS)
        throw std::runtime_error(std::string(what) + " failed: " + std::to_string(static_cast<int>(r)));
}

struct Context {
    PFN_vkGetInstanceProcAddr gipa = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t family = 0;
    std::string name;
    PFN_vkDestroyDevice destroyDevice = nullptr;
    PFN_vkDestroyInstance destroyInstance = nullptr;

    explicit Context(std::uint32_t adapter) {
#if defined(_WIN32)
        HMODULE library = LoadLibraryA("vulkan-1.dll");
        gipa = library ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(library, "vkGetInstanceProcAddr")) : nullptr;
#else
        void* library = dlopen("libvulkan.so.1", RTLD_NOW);
        gipa = library ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(library, "vkGetInstanceProcAddr")) : nullptr;
#endif
        if (!gipa)
            throw std::runtime_error("no Vulkan loader");
        auto createInstance = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &app;
        check(createInstance(&info, nullptr, &instance), "vkCreateInstance");
        auto load = [&](const char* n) { return gipa(instance, n); };
        destroyInstance = reinterpret_cast<PFN_vkDestroyInstance>(load("vkDestroyInstance"));
        auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(load("vkEnumeratePhysicalDevices"));
        std::uint32_t count = 0;
        enumerate(instance, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        enumerate(instance, &count, devices.data());
        if (adapter >= count)
            throw std::runtime_error("adapter out of range");
        physical = devices[adapter];
        VkPhysicalDeviceProperties props;
        reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(load("vkGetPhysicalDeviceProperties"))(physical, &props);
        name = props.deviceName;
        auto families = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(load("vkGetPhysicalDeviceQueueFamilyProperties"));
        families(physical, &count, nullptr);
        std::vector<VkQueueFamilyProperties> list(count);
        families(physical, &count, list.data());
        for (std::uint32_t i = 0; i < count; ++i)
            if ((list[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (list[i].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
                family = i;
                break;
            }
        float priority = 1;
        VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queueInfo.queueFamilyIndex = family;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        v13.dynamicRendering = VK_TRUE;
        v13.synchronization2 = VK_TRUE;
        VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &v13};
        v12.timelineSemaphore = VK_TRUE;
        v12.bufferDeviceAddress = VK_TRUE;
        v12.descriptorIndexing = VK_TRUE;
        v12.runtimeDescriptorArray = VK_TRUE;
        v12.descriptorBindingPartiallyBound = VK_TRUE;
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12};
        VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &features};
        deviceInfo.queueCreateInfoCount = 1;
        deviceInfo.pQueueCreateInfos = &queueInfo;
        check(reinterpret_cast<PFN_vkCreateDevice>(load("vkCreateDevice"))(physical, &deviceInfo, nullptr, &device), "vkCreateDevice");
        auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(load("vkGetDeviceProcAddr"));
        destroyDevice = reinterpret_cast<PFN_vkDestroyDevice>(gdpa(device, "vkDestroyDevice"));
        reinterpret_cast<PFN_vkGetDeviceQueue>(gdpa(device, "vkGetDeviceQueue"))(device, family, 0, &queue);
    }
    ~Context() {
        if (device)
            destroyDevice(device, nullptr);
        if (instance)
            destroyInstance(instance, nullptr);
    }
};
}

trial::Result trial::runNvrhi(const Workload& w) {
    Context context(w.adapter);
    Messages messages;
    Result result{"nvrhi", context.name, {}, {}, {}, {}};
    auto data = makeInstances(std::max(w.draws, w.instances));
    {
        // A static NVRHI build leaves dispatcher initialisation to the application.
        VULKAN_HPP_DEFAULT_DISPATCHER.init(context.gipa);
        VULKAN_HPP_DEFAULT_DISPATCHER.init(vk::Instance(context.instance));
        VULKAN_HPP_DEFAULT_DISPATCHER.init(vk::Device(context.device));
        nvrhi::vulkan::DeviceDesc deviceDesc;
        deviceDesc.errorCB = &messages;
        deviceDesc.instance = context.instance;
        deviceDesc.physicalDevice = context.physical;
        deviceDesc.device = context.device;
        deviceDesc.graphicsQueue = context.queue;
        deviceDesc.graphicsQueueIndex = static_cast<int>(context.family);
        deviceDesc.bufferDeviceAddressSupported = true;
        nvrhi::DeviceHandle device = nvrhi::vulkan::createDevice(deviceDesc);
        if (!device)
            throw std::runtime_error("nvrhi::vulkan::createDevice failed");
        // BEGIN WORKLOAD
        std::vector<float> corners{-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
        auto vs = device->createShader(nvrhi::ShaderDesc().setShaderType(nvrhi::ShaderType::Vertex).setEntryName(w.vertexEntry),
                                       w.vertex.data(), w.vertex.size_bytes());
        auto ps = device->createShader(nvrhi::ShaderDesc().setShaderType(nvrhi::ShaderType::Pixel).setEntryName(w.fragmentEntry),
                                       w.fragment.data(), w.fragment.size_bytes());
        nvrhi::VertexAttributeDesc attributes[] = {
            nvrhi::VertexAttributeDesc().setName("CORNER").setFormat(nvrhi::Format::RG32_FLOAT).setBufferIndex(0).setElementStride(8),
            nvrhi::VertexAttributeDesc().setName("OFFSET").setFormat(nvrhi::Format::RG32_FLOAT).setBufferIndex(1)
                .setElementStride(sizeof(InstanceData)).setIsInstanced(true),
            nvrhi::VertexAttributeDesc().setName("COLOR").setFormat(nvrhi::Format::RGBA32_FLOAT).setBufferIndex(1).setOffset(8)
                .setElementStride(sizeof(InstanceData)).setIsInstanced(true)};
        auto layout = device->createInputLayout(attributes, 3);
        auto vertices = device->createBuffer(nvrhi::BufferDesc().setByteSize(corners.size() * 4).setIsVertexBuffer(true)
                                                 .enableAutomaticStateTracking(nvrhi::ResourceStates::VertexBuffer).setDebugName("corners"));
        auto instances = device->createBuffer(nvrhi::BufferDesc().setByteSize(data.size() * sizeof(InstanceData)).setIsVertexBuffer(true)
                                                  .enableAutomaticStateTracking(nvrhi::ResourceStates::VertexBuffer).setDebugName("instances"));
        auto textureDesc = nvrhi::TextureDesc().setWidth(w.size).setHeight(w.size).setFormat(nvrhi::Format::RGBA8_UNORM)
                               .setIsRenderTarget(true).enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget).setDebugName("target");
        auto target = device->createTexture(textureDesc);
        auto staging = device->createStagingTexture(textureDesc.setIsRenderTarget(false), nvrhi::CpuAccessMode::Read);
        auto framebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(target));
        auto bindingLayout = device->createBindingLayout(nvrhi::BindingLayoutDesc().setVisibility(nvrhi::ShaderType::All)
                                                             .addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(Constants))));
        auto bindingSet = device->createBindingSet(nvrhi::BindingSetDesc().addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(Constants))),
                                                   bindingLayout);
        nvrhi::GraphicsPipelineDesc pipelineDesc;
        pipelineDesc.setInputLayout(layout).setVertexShader(vs).setPixelShader(ps).addBindingLayout(bindingLayout);
        pipelineDesc.renderState.rasterState.setFrontCounterClockwise(true).setCullBack();
        pipelineDesc.renderState.depthStencilState.setDepthTestEnable(false).setDepthWriteEnable(false);
        auto pipeline = device->createGraphicsPipeline(pipelineDesc, framebuffer->getFramebufferInfo());
        auto commands = device->createCommandList();
        commands->open();
        commands->writeBuffer(vertices, corners.data(), corners.size() * 4);
        commands->writeBuffer(instances, data.data(), data.size() * sizeof(InstanceData));
        commands->close();
        device->executeCommandList(commands);
        device->waitForIdle();

        auto frame = [&](bool many, Timing& timing, std::vector<std::uint8_t>& pixels) {
            std::vector<double> record, submit, gpu;
            auto timer = device->createTimerQuery();
            for (std::uint32_t f = 0; f < w.frames; ++f) {
                auto t0 = Clock::now();
                commands->open();
                commands->beginTimerQuery(timer);
                commands->clearTextureFloat(target, nvrhi::AllSubresources, nvrhi::Color(0, 0, 0, 1));
                nvrhi::GraphicsState state;
                state.setPipeline(pipeline).setFramebuffer(framebuffer).addBindingSet(bindingSet)
                    .setViewport(nvrhi::ViewportState().addViewportAndScissorRect(nvrhi::Viewport(float(w.size), float(w.size))))
                    .addVertexBuffer(nvrhi::VertexBufferBinding().setBuffer(vertices).setSlot(0).setOffset(0))
                    .addVertexBuffer(nvrhi::VertexBufferBinding().setBuffer(instances).setSlot(1).setOffset(0));
                commands->setGraphicsState(state);
                if (many) {
                    for (std::uint32_t i = 0; i < w.draws; ++i) {
                        Constants c{{0.01f, 0.01f}, 0.5f, float(i)};
                        commands->setPushConstants(&c, sizeof(c));
                        commands->draw(nvrhi::DrawArguments().setVertexCount(6).setStartInstanceLocation(i));
                    }
                } else {
                    Constants c{{0.004f, 0.004f}, 0.5f, 0};
                    commands->setPushConstants(&c, sizeof(c));
                    commands->draw(nvrhi::DrawArguments().setVertexCount(6).setInstanceCount(w.instances));
                }
                commands->endTimerQuery(timer);
                commands->close();
                auto t1 = Clock::now();
                device->executeCommandList(commands);
                device->waitForIdle();
                auto t2 = Clock::now();
                record.push_back(ms(t0, t1));
                submit.push_back(ms(t1, t2));
                gpu.push_back(device->getTimerQueryTime(timer) * 1000.0);
                device->resetTimerQuery(timer);
                device->runGarbageCollection();
            }
            timing = {median(record), median(submit), median(gpu)};
            commands->open();
            commands->copyTexture(staging, nvrhi::TextureSlice(), target, nvrhi::TextureSlice());
            commands->close();
            device->executeCommandList(commands);
            device->waitForIdle();
            size_t pitch = 0;
            auto* mapped = static_cast<const std::uint8_t*>(device->mapStagingTexture(staging, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Read, &pitch));
            pixels.resize(std::size_t{w.size} * w.size * 4);
            for (std::uint32_t y = 0; y < w.size; ++y)
                std::memcpy(&pixels[std::size_t{y} * w.size * 4], mapped + y * pitch, w.size * 4);
            device->unmapStagingTexture(staging);
        };
        // END WORKLOAD
        frame(true, result.manyDraws, result.manyPixels);
        frame(false, result.instanced, result.instancedPixels);
        device->waitForIdle();
    }
    return result;
}
