#pragma once
#include <haniya/ext_abi.h>
#include <haniya/extensions/Loader.hpp>
#include <haniya/script/Host.hpp>

namespace haniya::extensions {

struct DynamicLib {
    void* handle{};
    std::string path;
    std::string file;
    std::string digest;

    DynamicLib() = default;
    ~DynamicLib();
    DynamicLib(DynamicLib&& other) noexcept;
    DynamicLib& operator=(DynamicLib&& other) noexcept;
    DynamicLib(const DynamicLib&) = delete;
    DynamicLib& operator=(const DynamicLib&) = delete;

    static Result<DynamicLib> open(const std::filesystem::path& projectRoot, std::string_view relPath);
    void* symbol(const char* name) const noexcept;
    void close() noexcept;
};

struct LoadedRecord {
    DynamicLib lib;
    HaniyaExtensionUnregisterFn unregisterFn{};
    void* state{};
    ExtensionInfo info;
};

struct ExtensionManager::Impl {
    std::vector<LoadedRecord> records;
    std::vector<ExtensionInfo> infos;
    std::map<std::string, double> metrics;
    script::Host* host{};
};

Error mapExtError(int32_t code, std::string_view path, std::string_view msg);

}  // namespace haniya::extensions
