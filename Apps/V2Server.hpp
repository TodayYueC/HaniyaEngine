#pragma once
#include "Seed.hpp"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace haniya {
struct ServerOptions {
    std::filesystem::path project;
    std::filesystem::path data;   // For ctx.files, instead of a folder of the server's own below the user's.
    std::filesystem::path fonts;  // Texts are still measured.
    std::vector<std::string> arguments;
    std::uint64_t seed = newSeed();
    std::uint64_t ticks = 0;      // Ends after so many; 0 goes on until it is told to stop.
    bool json = false;            // One JSON object a line instead of plain text.
};
// A v2 game in real time without window, sound and GPU, until it quits, is interrupted (Ctrl+C) or terminated.
void runServer(const ServerOptions& options);
}
