#pragma once
// Machine code of the scripts a release ships, made with the C compiler of this computer.
#include "Internal.hpp"

namespace haniya::cook {
struct CCompiler {
    std::string name;             // With its version.
    std::filesystem::path setup;  // Of Visual Studio: the script that sets up its environment.
    std::string command;          // Of others: cc, clang...
};
// Null when there is none. HANIYA_CC names one that is not found otherwise.
std::optional<CCompiler> findCompiler();

struct NativeScripts {
    std::shared_ptr<const Bytes> library;
    std::string compiler;
    std::size_t functions{};                // Compiled ones.
    std::vector<std::string> interpreted{}; // Those that are not, and why.
    std::vector<std::string> notes{};       // What the author should know.
};
// As the node "scripts" and one for every C file: what is compiled is used again as long as its module stays the same.
Result<NativeScripts> compileScripts(const CCompiler&, const std::map<std::string, std::string>& modules, Builder&, const KnownNodes&);
}
