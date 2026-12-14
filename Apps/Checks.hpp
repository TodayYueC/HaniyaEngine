#pragma once
#include <filesystem>
#include <nlohmann/json.hpp>

namespace haniya {
nlohmann::json checkScene(const std::filesystem::path& sceneFile,
                          const std::filesystem::path& suiteFile,
                          const char* proposal, bool save);
nlohmann::json checkHelp();
}
