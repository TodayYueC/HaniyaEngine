// What extensions say about Vulkan, read before there is a device; see haniya/ext_abi.h.
#include "Staging.hpp"
#include <algorithm>

namespace haniya::extensions {

Status checkAbi(const DynamicLib& lib, std::string_view path) {
    // Asked first: nothing else can be called safely when the two sides disagree about the structs.
    const auto abi = reinterpret_cast<HaniyaExtensionAbiFn>(lib.symbol("haniya_extension_abi"));
    if (!lib.symbol("haniya_extension_register"))
        return Error{ErrorCode::MissingInput, std::string(path), "missing required symbol 'haniya_extension_register'"};
    if (const auto version = abi ? abi() : 1u; version != HANIYA_EXT_ABI_VERSION)
        return Error{ErrorCode::Unsupported, std::string(path),
                     "built for extension ABI " + (abi ? std::to_string(version) : std::string("1 or without haniya_extension_abi")) +
                         ", but this engine has ABI " + std::to_string(HANIYA_EXT_ABI_VERSION) +
                         "; rebuild the extension with the haniya/ext.hpp of this engine"};
    return {};
}

Status readNative(const DynamicLib& lib, std::string_view path, std::vector<NativePart>& out) {
    const auto ask = reinterpret_cast<HaniyaExtensionVulkanFn>(lib.symbol("haniya_extension_vulkan"));
    if (!ask) return {};
    const auto wrong = [&](std::string what) { return Error{ErrorCode::InvalidValue, std::string(path), "haniya_extension_vulkan: " + what}; };
    uint32_t count = 0;
    const HaniyaVulkanDesc* all = ask(&count);
    if (count && !all) return wrong("returned nothing");
    for (uint32_t i = 0; i < count; ++i) {
        const auto& d = all[i];
        if (d.struct_size != sizeof(HaniyaVulkanDesc)) return wrong("struct_size of description " + std::to_string(i) + " is not sizeof(HaniyaVulkanDesc)");
        if (!plainName(d.name)) return wrong("description " + std::to_string(i) + " has no name");
        if (d.feature_count && !d.features) return wrong(std::string(d.name) + ": features is null");
        for (uint32_t f = 0; f < d.feature_count; ++f)
            if (!plainName(d.features[f].name)) return wrong(std::string(d.name) + ": write features with HANIYA_VULKAN_FEATURE");
        if (std::ranges::any_of(out, [&](const auto& other) { return other.name == d.name; }))
            return Error{ErrorCode::Conflict, std::string(path), "duplicate name in haniya_extension_vulkan: " + std::string(d.name)};
        out.push_back({std::string(path), d.name, &d, nullptr, nullptr});
    }
    return {};
}

Result<std::vector<NativePart>> nativeParts(const std::filesystem::path& projectRoot, const std::vector<std::string>& relPaths) {
    std::vector<NativePart> out;
    for (const auto& path : relPaths) {
        auto opened = DynamicLib::open(projectRoot, path);
        if (auto* error = std::get_if<Error>(&opened)) return *error;
        const auto library = std::make_shared<DynamicLib>(std::get<DynamicLib>(std::move(opened)));
        if (auto error = checkAbi(*library, path)) return *error;
        const auto first = out.size();
        if (auto error = readNative(*library, path, out)) return *error;
        for (auto i = first; i < out.size(); ++i) out[i].library = library;
    }
    return out;
}

const std::vector<NativePart>& ExtensionManager::native() const noexcept { return impl_->native; }
}  // namespace haniya::extensions
