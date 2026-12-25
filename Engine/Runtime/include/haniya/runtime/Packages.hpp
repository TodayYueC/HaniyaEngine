#pragma once
// Optional packages (package.haniya): what a project asks for by name, found in its own Packages/ or beside the
// program. Zero third-party types appear here.
#include <haniya/base/Result.hpp>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace haniya::runtime {
struct Package {
    // Runtime packages come with the game. Build packages only make content; a release has what they made and not them.
    enum class Use { Runtime, Build };
    std::string name;     // What scripts import, as "@haniya/physics-jolt".
    std::string version;  // "1.2.3"
    std::string summary, license;
    Use use = Use::Runtime;
    std::filesystem::path folder;
    std::string library;   // A C++ extension below the folder, without its ending; empty for none.
    std::string entry;     // The TypeScript that `name` stands for; its folder belongs to the package. Empty for none.
    std::vector<std::string> licenses;               // Files that come with whatever uses the package.
    std::map<std::string, std::string> dependencies; // Names and versions, such as "^1.2".
    bool operator==(const Package&) const = default;

    // The module that stands for it in a game, below the folder of its modules: "packages/@haniya/physics-jolt/index.js".
    std::string module() const;
    std::string modules() const;  // The folder of that: "packages/@haniya/physics-jolt/".
};

// Whether a version is one of those that "1", "1.2", "1.2.3", "^1.2.3", "~1.2.3", ">=1.2" or "*" mean. Such a range has to be valid.
bool inRange(std::string_view version, std::string_view range);
bool isRange(std::string_view range);

// Where the packages of the engine are: packages/ beside the program.
std::filesystem::path enginePackages();
// Every package in a folder, by name. Those that cannot be read say why.
std::map<std::string, base::Result<Package>> packagesIn(const std::filesystem::path& folder);
// Those a project wants and all that they need, each after what it needs. A copy in Packages/ of the project comes before that of the engine.
base::Result<std::vector<Package>> resolvePackages(const std::filesystem::path& project, const std::map<std::string, std::string>& wanted,
                                                   const std::filesystem::path& engine = enginePackages());
}  // namespace haniya::runtime
