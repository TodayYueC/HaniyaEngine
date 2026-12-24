#pragma once
// Programs of the development tools, such as the TypeScript compiler, run and waited for.
#include <haniya/cook/Store.hpp>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace haniya::cook {
struct Command {
    std::filesystem::path program;
    std::vector<std::string> arguments{};
    std::filesystem::path folder{};          // To run in; that of this program unless given.
    // Given, they are all the variables the program sees, as "name", "value".
    std::vector<std::pair<std::string, std::string>> variables{};
    std::function<bool()> stop{};            // Asked again and again; true ends the program.
};
struct Ran {
    int code{};
    std::string output;    // What it printed, without carriage returns.
    bool stopped = false;   // By `stop`.
};
Result<Ran> run(const Command&);
// What this program sees, for one that shall see almost the same.
std::vector<std::pair<std::string, std::string>> variables();
}
