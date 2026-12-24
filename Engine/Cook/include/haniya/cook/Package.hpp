#pragma once
// A release with the program that plays it: a folder and a ZIP file that run on a computer without the engine.
#include <haniya/cook/Store.hpp>
#include <functional>

namespace haniya::cook {
struct Packaging {
    std::filesystem::path players;   // The folder "players" of the development tools.
    std::filesystem::path wideFont;  // The font for Chinese, Japanese and Korean, which adds 8 MB.
    enum class WideFont { IfShown, Always, Never } wide = WideFont::IfShown;
    std::filesystem::path zip{};     // Beside the folder unless given.
    bool run = true;                 // Starts the game out of the ZIP file before anything is replaced.
};
struct Checked {
    std::string name, program;       // Of the game, and the file that starts it.
    std::size_t files{};
    std::uint64_t bytes{};
    bool ran = false;
    double readyMs{}, firstPictureMs{};
    std::vector<std::string> notes{};
};
struct Packed {
    std::filesystem::path zip;
    std::uint64_t zipBytes{};
    Checked checked{};
};
struct Checking {
    bool run = true;
    std::vector<std::filesystem::path> hidden{};  // Folders that nothing in the package may name, beside the user's own.
    std::function<bool()> stop{};
};
// Knows nothing but the ZIP file: unpacks it into an empty folder, compares every file with the list in it, looks for
// missing licenses, source code and paths of this computer, and plays the first second.
[[nodiscard]] Result<Checked> checkPackage(const std::filesystem::path& zip, const Checking& = {});
}
