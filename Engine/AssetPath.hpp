#pragma once
#include <filesystem>
#include <stdexcept>
#include <string_view>

namespace haniya {
inline std::filesystem::path assetPath(std::string_view utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

inline std::filesystem::path resolveAsset(const std::filesystem::path& root, const std::string& name) {
    const auto file = std::filesystem::weakly_canonical(root / assetPath(name));
    const auto relative = file.lexically_relative(root);
    if (relative.empty() || *relative.begin() == ".." || !std::filesystem::is_regular_file(file))
        throw std::runtime_error("missing asset or outside scene root: " + name);
    return file;
}
}
