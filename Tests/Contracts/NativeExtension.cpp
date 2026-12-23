// An extension that does wrong with Vulkan what HANIYA_NATIVE_TEST says, for Tests/NativeExtension.py.
#include <haniya/ext.hpp>
#include <haniya/ext_vulkan.h>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
std::string mode() {
#ifdef _MSC_VER
    char text[32]{};
    size_t size = 0;
    (void)getenv_s(&size, text, "HANIYA_NATIVE_TEST");
    return text;
#else
    const char* text = std::getenv("HANIYA_NATIVE_TEST");
    return text ? text : "";
#endif
}

int stopped = 0;
const char* const none[] = {"VK_HANIYA_dreams", "VK_KHR_swapchain", nullptr};
const HaniyaVulkanFeature old[] = {HANIYA_VULKAN_FEATURE(VkPhysicalDeviceTimelineSemaphoreFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES, timelineSemaphore)};
const HaniyaVulkanFeature broken[] = {{"nonsense", VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, 24, 30}};

int32_t record(void*, const HaniyaVulkanPass* pass, HaniyaExtError* err) {
    const auto m = mode();
    if (m == "record") return haniya::ext::fail(err, HANIYA_EXT_ERROR, "no more ideas");
    if (m == "silent") return HANIYA_EXT_ERROR;
    if (m == "ask") {
        HaniyaVulkanImage image;
        return pass->image(pass->ctx, "paper", &image, err);
    }
    // Nothing to draw, but what the pass names is there.
    HaniyaVulkanImage image;
    HaniyaVulkanBuffer buffer;
    HaniyaBufferView numbers;
    if (auto e = pass->image(pass->ctx, "stored", &image, err)) return e;
    if (image.layout != VK_IMAGE_LAYOUT_GENERAL || image.width != 8 || !image.view) return haniya::ext::fail(err, HANIYA_EXT_ERROR, "stored image");
    if (auto e = pass->image(pass->ctx, "seen", &image, err)) return e;
    if (image.layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL || !image.image) return haniya::ext::fail(err, HANIYA_EXT_ERROR, "sampled image");
    if (auto e = pass->buffer(pass->ctx, "data", &buffer, err)) return e;
    if (buffer.size != 64 || !buffer.address) return haniya::ext::fail(err, HANIYA_EXT_ERROR, "buffer");
    if (auto e = pass->uniform(pass->ctx, "many", &numbers, err)) return e;
    if (numbers.count != 16 || numbers.dtype != HANIYA_DTYPE_F32 || static_cast<const float*>(numbers.data)[15] != 16) return haniya::ext::fail(err, HANIYA_EXT_ERROR, "uniform");
    if (pass->rendering || pass->has_camera) return haniya::ext::fail(err, HANIYA_EXT_ERROR, "a compute pass without a camera");
    // Fill the storage image, and run something when that is done.
    const auto get = [&](const char* name) { return pass->device->get_device_proc(pass->device->device, name); };
    if (auto e = pass->image(pass->ctx, "stored", &image, err)) return e;
    const VkClearColorValue color{{0.25f, 0.5f, 1.0f, 1.0f}};
    const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    reinterpret_cast<PFN_vkCmdClearColorImage>(get("vkCmdClearColorImage"))(pass->commands, image.image, image.layout, &color, 1, &all);
    pass->later(pass->ctx, [](void* count) { ++*static_cast<int*>(count); }, &stopped);
    return HANIYA_EXT_OK;
}

HaniyaVulkanDesc part() {
    const auto m = mode();
    HaniyaVulkanDesc d{};
    d.struct_size = sizeof d;
    d.name = "test";
    d.record = record;
    if (m == "missing" || m == "without") d.extensions = none;
    if (m == "old") d.features = old, d.feature_count = 1;
    if (m == "broken") d.features = broken, d.feature_count = 1;
    if (m == "size") d.struct_size = 8;
    if (m == "without") d.unavailable = [](void*, const char*) {};
    if (m == "start") d.start = [](void*, const HaniyaVulkanDevice*, HaniyaExtError* err) { return haniya::ext::fail(err, HANIYA_EXT_ERROR, "not today"); };
    d.stop = [](void*) { std::fprintf(stderr, "later %s\n", stopped ? "ran before stop" : "never ran"); };
    return d;
}
}  // namespace

extern "C" HANIYA_EXT_EXPORT const HaniyaVulkanDesc* haniya_extension_vulkan(uint32_t* count) {
    static HaniyaVulkanDesc d;
    d = part();
    *count = 1;
    return &d;
}

extern "C" HANIYA_EXT_EXPORT int32_t haniya_extension_register(const HaniyaHostApi*, HaniyaExtensionDesc* out, HaniyaExtError*) {
    *out = {sizeof(HaniyaExtensionDesc), "native_test", "1.0.0", "MIT", nullptr};
    return HANIYA_EXT_OK;
}
