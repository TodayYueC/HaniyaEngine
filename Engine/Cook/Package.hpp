#pragma once
#include <haniya/cook/Package.hpp>
#include <haniya/runtime/Project.hpp>

namespace haniya::cook {
inline constexpr const char* packageList = "manifest.json";
// Adds the player to a release in `folder`, writes the ZIP file and checks it. `showsWide` says whether the game
// shows Chinese, Japanese or Korean.
Result<Packed> package(const std::filesystem::path& folder, const runtime::ProjectManifest&, const std::filesystem::path& zip, const Packaging&, const Checking&, bool showsWide);
// Whether a module or scene has such text, as characters or as \u escapes.
bool hasWideText(std::string_view);
}
