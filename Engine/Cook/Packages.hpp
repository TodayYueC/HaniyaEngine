#pragma once
// npm packages in a project: what the game imports of them becomes modules of the game below dist/npm/.
#include <haniya/cook/Store.hpp>
#include <functional>
#include <map>
#include <set>

namespace haniya::cook::packages {
inline constexpr const char* folder = "npm";
inline constexpr const char* licenses = "licenses.txt";
using Files = std::map<std::string, std::string>;  // By the path in dist/.

struct Use {
    std::set<std::string> names;  // "*" is all of them, "__whole" one object with all.
    std::set<std::string> from;   // The modules that import it.
};
// By package. The modules are as esbuild writes them.
std::map<std::string, Use> used(const Files& modules);
// Packages of the engine and of the project (package.haniya) that the game has as modules in dist/, by name. They are not of npm.
using Own = std::map<std::string, std::string>;
// The same module, importing dist/npm/ instead of packages, or what `own` says. Lines stay where they are.
std::string rewritten(const std::string& module, const std::string& text, const Own& own);

struct Bundled {
    Files files;
    std::vector<std::string> notes;
};
// `esbuild` runs it in the project's folder. `work` is a folder to write to.
using Esbuild = std::function<Result<std::string>(const std::vector<std::string>& arguments, bool& good)>;
Result<Bundled> bundle(const std::map<std::string, Use>&, const std::filesystem::path& project, const std::filesystem::path& work, const Esbuild& esbuild);
}
