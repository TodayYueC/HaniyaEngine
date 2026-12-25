#pragma once
// The TypeScript compiler and esbuild, told apart from the code they read: when one of them breaks down, that is no
// mistake of the author, and a second try nearly always goes through.
#include "Process.hpp"

namespace haniya::cook {
struct Compiler {
    std::string name;                     // As messages have it.
    std::string mistake;                  // Stands in what it says about code that is wrong.
    std::filesystem::path log;            // Takes everything it said when it broke down.
    std::function<void()> again{};        // Before the second try.
};
// Runs it, and once more after a breakdown, which `notes` then tell. After a second one the error is a sentence with the
// path of the log. Mistakes in the code are an ordinary result.
Result<Ran> run(const Compiler&, const Command&, std::vector<std::string>& notes);
}
