#pragma once
// src/*.ts of a project become dist/*.js, which games run, with the programs in the "typescript" folder.
#include <haniya/cook/Store.hpp>
#include <atomic>
#include <functional>

namespace haniya::cook {
struct ScriptJob {
    std::filesystem::path tools;  // The folder "typescript" of the development tools.
    std::string declarations{};   // Of the engine and the project's extensions; found out when empty.
    bool check = false;           // Writes nothing; fails when dist/ is not what src/ gives.
    bool types = true;            // Whether they are checked. Code is written before, unless it cannot be read.
    std::function<void()> written{};            // dist/ is new; the types are still being checked.
    const std::atomic<bool>* stop = nullptr;
};
struct ScriptsMade {
    std::size_t modules{}, changed{};  // Files of dist/, and how many of them are not what they were.
    std::vector<std::string> notes{};  // What the author should know.
    bool stopped = false;
};
// Writes the declarations of the engine to .haniya/engine.d.ts of the project, where editors find them, and keeps there
// what makes the next check faster. An error has one line for each mistake, as "src/main.ts:12:5: TS2322: ...", and no path of its own.
[[nodiscard]] Result<ScriptsMade> makeScripts(const std::filesystem::path& project, const ScriptJob&);

enum class ScriptState {
    None,     // The project has no TypeScript.
    Foreign,  // Something else wrote dist/, or it came without its source maps: nobody knows how old it is.
    Missing,  // There is no dist/.
    Stale,    // A source, or what npm installed, is not what dist/ was made of.
    Current,
};
[[nodiscard]] ScriptState scriptState(const std::filesystem::path& project);
}
