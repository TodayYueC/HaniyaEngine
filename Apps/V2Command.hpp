#pragma once
#include <nlohmann/json.hpp>
#include <atomic>

namespace haniya {
// haniya v2, test and profile: v2 projects without a window.
nlohmann::json v2Command(int argc, char** argv);
// In a window that reloads what changes. Not in builds without one.
nlohmann::json previewCommand(int argc, char** argv);
// Makes everything of a project that can be made before it runs, in Apps/V2Build.cpp.
nlohmann::json buildCommand(int argc, char** argv);
nlohmann::json packCommand(int argc, char** argv);    // The same with the player, as a ZIP file.
nlohmann::json verifyCommand(int argc, char** argv);  // Such a ZIP file.
// src/ becomes dist/, in Apps/V2Scripts.cpp.
nlohmann::json scriptsCommand(int argc, char** argv);
// Does that for another command when dist/ is out of date, and says so; null when there is nothing to say.
nlohmann::json freshScripts(const std::string& project, bool types, const std::atomic<bool>* stop = nullptr);
std::string textHost();  // Tells apart what text is measured and drawn with.
// From a release back to its TypeScript, with the map that build --out wrote.
nlohmann::json traceCommand(int argc, char** argv);
// Changes to the scene of a project, as the preview window makes them.
nlohmann::json editCommand(int argc, char** argv);
// describe, new and dts, in Apps/V2Guide.cpp.
nlohmann::json guideCommand(int argc, char** argv);
std::string usageOf(const std::string& command);  // From Apps/Guide/Guide.json, which says what every command does.
std::string commandNames();
bool isGuided(const std::string& command, bool onlyV2);  // onlyV2: v1 has no command of this name.
std::string operationNames();  // Of haniya v2.
bool isV2Command(int argc, char** argv);
std::string helpFor(int argc, char** argv);  // What to read after an error.
}
