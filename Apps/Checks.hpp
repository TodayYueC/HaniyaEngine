#pragma once
#include "Engine/Checks.hpp"

namespace haniya {
nlohmann::json checkScene(const std::filesystem::path& sceneFile,
                          const std::filesystem::path& suiteFile,
                          const char* proposal, bool save, const CoverageReader& coverage = {});
nlohmann::json checkHelp();
}
