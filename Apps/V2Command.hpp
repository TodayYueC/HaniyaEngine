#pragma once
#include <nlohmann/json.hpp>

namespace haniya {
// haniya v2, test and profile: v2 projects without a window.
nlohmann::json v2Command(int argc, char** argv);
// In a window that reloads what changes. Not in builds without one.
nlohmann::json previewCommand(int argc, char** argv);
// Makes everything of a project that can be made before it runs, in Apps/V2Build.cpp.
nlohmann::json buildCommand(int argc, char** argv);
// From a release back to its TypeScript, with the map that build --out wrote.
nlohmann::json traceCommand(int argc, char** argv);
// Changes to the scene of a project, as the preview window makes them.
nlohmann::json editCommand(int argc, char** argv);
bool isV2Command(int argc, char** argv);
}
