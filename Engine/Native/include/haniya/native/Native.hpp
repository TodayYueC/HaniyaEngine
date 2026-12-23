#pragma once
// Gives native extensions the engine's Vulkan device (haniya/ext_vulkan.h). No Vulkan type appears here.
#include <haniya/extensions/Loader.hpp>
#include <haniya/renderer/Native.hpp>

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace haniya::native {
template<class T> using Result = base::Result<T>;

// What a device has to be made with for a project, and what of its extensions goes without, by name, with the reason.
struct Plan {
    gpu::DeviceNeeds needs;
    std::map<std::string, std::string> unavailable;
};
// Fails when an extension cannot do without something that the GPU lacks, and names it.
[[nodiscard]] Result<Plan> plan(const std::filesystem::path& projectRoot, const std::vector<std::string>& extensions,
                                const gpu::Instance& instance, std::optional<std::uint32_t> adapter);

// The parts of a session's extensions on one device. It ends before the session and the device.
class Parts {
public:
    // Null when there are none.
    [[nodiscard]] static Result<std::unique_ptr<Parts>> start(gpu::Device& device, const extensions::ExtensionManager& manager, const Plan& plan);
    ~Parts();  // Waits for the GPU.
    std::map<std::string, std::string> problems() const;  // For script::SystemInfo::native.
    renderer::NativeRecorder recorder();  // Valid as long as this.

    struct Impl;
private:
    explicit Parts(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}  // namespace haniya::native
