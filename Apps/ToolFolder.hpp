#pragma once
#include <filesystem>

namespace haniya {
// The Tools folder that belongs to a program: beside it or beside a folder above it. Empty when there is none.
inline std::filesystem::path toolFolder(const std::filesystem::path& from) {
    for (auto above = std::filesystem::absolute(from);; above = above.parent_path()) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(above / "Tools" / "BuildTs.py", ec)) return above / "Tools";
        if (above == above.parent_path()) return {};
    }
}
}
