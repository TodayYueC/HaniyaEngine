#pragma once
#include <cstdint>
#include <filesystem>
#include <vector>

namespace haniya {
// A picture that is there already stays and is an error, unless `overwrite` says to take its place, which happens in one step
// once the new one is whole.
void writePng(const std::vector<std::uint8_t>& image, const std::filesystem::path& path, int columns, int rows, bool overwrite = false);
}
