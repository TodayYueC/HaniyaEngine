#pragma once
#include <filesystem>
#include <string>
#include <string_view>

// Text is UTF-8 everywhere in the engine. path::string() and path(std::string) use the code page of the Windows
// system instead: names it does not hold throw, others silently differ from the same name in a file.
namespace haniya::base {
[[nodiscard]] inline std::string pathText(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}
[[nodiscard]] inline std::filesystem::path pathOf(std::string_view utf8) { return std::u8string(utf8.begin(), utf8.end()); }
}
