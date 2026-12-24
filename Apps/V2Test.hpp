#pragma once
#include "V2Host.hpp"

namespace haniya {
// Runs the project's defineTest tests, each in a fresh game. `filter` picks those whose name contains it.
nlohmann::json runTests(V2Host& host, const std::filesystem::path& project, const std::string& filter, std::uint64_t maxSteps,
                        const std::filesystem::path& records = {});
}
