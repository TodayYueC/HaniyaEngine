#pragma once
#include "NativeScripts.hpp"
#include "Strip.hpp"

namespace haniya::cook {
// Replaces an earlier release in `folder`, never anything else. An empty `map` writes none.
Result<Released> writeRelease(Opened&, const Hosting&, const script::Program&, const Stripped&, const std::optional<NativeScripts>&, Builder&, Sources&, const KnownNodes&, const std::filesystem::path& folder,
                              const std::filesystem::path& map);
// Copies them with their licenses: those asked for, those used, and those that files of the release need.
Result<std::vector<std::string>> packDecoders(const std::filesystem::path& release, const std::vector<std::string>& asked, const std::vector<std::string>& used);
// Runs the first second of the game.
Result<std::vector<Standing>> standingObjects(runtime::Session&);
}
