#pragma once
#include <cstdint>
#include <filesystem>
#include <vector>

namespace haniya {
void writePng(const std::vector<std::uint8_t>& image, const std::filesystem::path& path, int columns, int rows);
}
