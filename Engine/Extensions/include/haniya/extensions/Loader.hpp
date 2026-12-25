#pragma once
// Native C++ extension dynamic library manager (M1-D). Zero OS or third-party headers appear here.
#include <haniya/assets/Importer.hpp>
#include <haniya/script/Types.hpp>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct HaniyaVulkanDesc;  // haniya/ext_abi.h
struct HaniyaMixBlock;
namespace haniya::script {
class Host;
}

namespace haniya::extensions {
using base::Error;
using base::ErrorCode;
using world::Status;
template<class T> using Result = base::Result<T>;

// A library: `path` below `root`, with or without the ending that such files have on this system.
struct ExtensionFile {
    std::filesystem::path root;
    std::string path;
    std::string package{};  // The one it belongs to, if any.
    bool operator==(const ExtensionFile&) const = default;
};

struct ExtensionInfo {
    std::string name;
    std::string version;
    std::string license;
    std::string path;
    std::string file{};  // The library `path` stands for, below `root`.
    std::filesystem::path root{};
    std::string package{};
    std::string digest;
    std::vector<std::string> functions;
    std::vector<std::string> operators;
    std::vector<std::string> systems, events;
    std::vector<std::string> importers;
    std::vector<std::string> gpuOperators;
};

// One description of what an extension does with Vulkan itself.
struct NativePart {
    std::string extension, name;
    const HaniyaVulkanDesc* description{};
    void* state{};  // What registering returned; null from nativeParts.
    std::shared_ptr<const void> library;  // Keeps the description where nothing else does.
};
// Asks extensions without registering them, for the needs of a device that is still to be made.
[[nodiscard]] Result<std::vector<NativePart>> nativeParts(const std::vector<ExtensionFile>& files);

// What an extension does with the sound; see HaniyaMixerDesc.
struct Mixing {
    std::string name;
    void (*mix)(void* user, const HaniyaMixBlock* block){};
    void* user{};
};

// Owns loaded project native extension libraries. Must outlive any Simulation/Host using its callbacks;
// destructor invokes each extension's unregister(state) and unloads all dynamic libraries in reverse order.
class ExtensionManager {
public:
    ExtensionManager();
    ~ExtensionManager();
    ExtensionManager(const ExtensionManager&) = delete;
    ExtensionManager& operator=(const ExtensionManager&) = delete;

    // Loads and validates one extension. Any error leaves manager & targets untouched.
    [[nodiscard]] Status load(const ExtensionFile& file,
                              world::Simulation& simulation, content::Registry& registry,
                              const std::shared_ptr<assets::Importers>& importers, script::Services& services);
    // The host whose components native systems query. Call it before the first step.
    void attach(script::Host& host);

    // Explicitly unloads all extensions in reverse load order (safe to call multiple times).
    void unloadAll();

    const std::vector<ExtensionInfo>& loaded() const noexcept;
    const std::vector<NativePart>& native() const noexcept;  // Without library: valid as long as they are loaded.
    const std::vector<Mixing>& mixers() const noexcept;      // Valid as long as they are loaded.
    std::map<std::string, double> metrics() const;

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

// What a shared library of the project exports under a name, for as long as it is held.
[[nodiscard]] Result<std::shared_ptr<const void>> exportOf(const std::filesystem::path& projectRoot, std::string_view relPath, const char* name);

}  // namespace haniya::extensions
