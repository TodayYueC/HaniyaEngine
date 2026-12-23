#pragma once
#include "Engine/Checks.hpp"

namespace haniya {
struct DesktopCommands {
    nlohmann::json (*editor)(int argc, char** argv);
    nlohmann::json (*render)(int argc, char** argv, const Simulation& simulation);
    CoverageReader coverage;
    nlohmann::json (*module)(int argc, char** argv) = nullptr;
    nlohmann::json (*v2)(int argc, char** argv) = nullptr;
    bool (*isV2)(int argc, char** argv) = nullptr;
    std::string (*help)(int argc, char** argv) = nullptr;
};

int commandMain(int argc, char** argv, const DesktopCommands* desktop = nullptr);
int commandInteger(std::string_view text, int limit);
nlohmann::json gameState(const Simulation& simulation);
}
