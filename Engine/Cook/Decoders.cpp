// Which libraries of "formats" a release takes along: none, unless the game reads such files while it runs.
#include "Internal.hpp"
#include "Release.hpp"
#include <haniya/base/Paths.hpp>
#include <algorithm>
#include <fstream>

namespace haniya::cook {
namespace fs = std::filesystem;

Result<std::vector<std::string>> packDecoders(const fs::path& release, const std::vector<std::string>& asked, const std::vector<std::string>& used) {
    std::set<std::string> wanted(asked.begin(), asked.end());
    wanted.insert(used.begin(), used.end());
    // Files that came along are there to be read.
    std::error_code ec;
    const auto table = importers::standard();
    for (const auto& entry : fs::recursive_directory_iterator(release, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const auto* format = table.find(base::pathText(entry.path().filename()));
        if (!format) continue;
        for (const auto& module : importers::modules())
            if (std::find(module.formats.begin(), module.formats.end(), format->name()) != module.formats.end()) wanted.emplace(module.name);
    }
    for (const auto& name : wanted) {
        const auto file = importers::moduleFile(name);
        const auto from = importers::programFolder() / base::pathOf(file), to = release / base::pathOf(file);
        fs::create_directories(to.parent_path(), ec);
        for (const auto& [a, b] : {std::pair{from, to}, std::pair{fs::path(from).replace_extension(".txt"), fs::path(to).replace_extension(".txt")}})
            if (!fs::copy_file(a, b, fs::copy_options::overwrite_existing, ec))
                return Error{ErrorCode::MissingInput, base::pathText(a), "the game reads files that need it, and it cannot be copied: " + ec.message()};
    }
    return std::vector<std::string>(wanted.begin(), wanted.end());
}
}
