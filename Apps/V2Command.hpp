#pragma once
#include <nlohmann/json.hpp>

namespace haniya {
// haniya v2, test and profile: v2 projects without a window.
nlohmann::json v2Command(int argc, char** argv);
// In a window that reloads what changes. Not in builds without one.
nlohmann::json previewCommand(int argc, char** argv);
bool isV2Command(int argc, char** argv);
}
