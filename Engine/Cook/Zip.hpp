#pragma once
// ZIP files with the same bytes for the same content, on every computer and at every time.
#include <haniya/cook/Store.hpp>
#include <filesystem>
#include <functional>

namespace haniya::cook {
struct ZipFile {
    std::string name;      // In the archive, with forward slashes.
    bool program = false;  // May be run where files have such a mark.
};
// The files of a folder, in this order. `stop` is asked between blocks of data.
Status writeZip(const std::filesystem::path& zip, const std::filesystem::path& folder, const std::vector<ZipFile>&, const std::function<bool()>& stop = {});
// Writes all files into a folder and compares their checksums. Names that lead out of it, and two that are one on
// Windows, are errors.
Result<std::vector<std::string>> readZip(const std::filesystem::path& zip, const std::filesystem::path& folder);
// Whether the archive can be read and has these files.
bool zipHas(const std::filesystem::path& zip, const std::vector<std::string>& names);
}
