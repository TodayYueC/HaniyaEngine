#pragma once
#include <filesystem>
#include <string_view>

namespace haniya {
inline std::filesystem::path assetPath(std::string_view utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}
}
