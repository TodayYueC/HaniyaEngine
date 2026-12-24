#pragma once
#include "NativeScripts.hpp"
#include "Strip.hpp"

namespace haniya::cook {
struct Destination {
    std::filesystem::path folder, map;
    std::optional<Packaging> package{};  // With the name of its ZIP file.
    std::function<bool()> stop{};
};
// Replaces an earlier release in the folder, never anything else.
Result<Released> writeRelease(Opened&, const Hosting&, const script::Program&, const Stripped&, const std::optional<NativeScripts>&, Builder&, Sources&, const KnownNodes&, const Destination&);
// Copies them with their licenses: those asked for, those used, and those that files of the release need.
Result<std::vector<std::string>> packDecoders(const std::filesystem::path& release, const std::vector<std::string>& asked, const std::vector<std::string>& used);
// Runs the first second of the game.
Result<std::vector<Standing>> standingObjects(runtime::Session&);
}
