#pragma once
#include "Replay.hpp"
#include <functional>

namespace haniya {
// Optional renderer hook. The CPU runner has no platform, graphics or UI dependency.
using CoverageReader = std::function<std::vector<std::size_t>(const Simulation&)>;
nlohmann::json evaluate(const Scene& scene, const std::filesystem::path& suiteFile,
                        const CoverageReader& readCoverage = {});
}
