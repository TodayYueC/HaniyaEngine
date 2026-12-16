#pragma once
#include "Engine/Checks.hpp"

namespace haniya {
struct DesktopCommands {
    nlohmann::json (*editor)(int argc, char** argv);
    nlohmann::json (*render)(int argc, char** argv, const Simulation& simulation);
    CoverageReader coverage;
};

int commandMain(int argc, char** argv, const DesktopCommands* desktop = nullptr);
int commandInteger(std::string_view text, int limit);
nlohmann::json gameState(const Simulation& simulation);
}
