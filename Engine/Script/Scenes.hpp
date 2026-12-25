#pragma once
// The scenes that are open, loading or wanted; the host keeps them across reloads.
#include "Internal.hpp"

namespace haniya::script {
// Starts loading what the scene needs and the game does not have.
void loadScene(Host::Impl&, OpenScene&);
// What came of a request that belongs to a scene; false when it belongs to none.
bool sceneHears(Host::Impl&, std::uint64_t request, const std::string* failed);
// The content that has to stay for scenes, by key; with `all` also for those that are not complete yet.
std::vector<std::string> sceneRoots(const Host::Impl&, bool all);
void settleScenes(Host::Impl&, bool committed);  // After a step.
// The keys of the content on demand that a scene is made of, needs first, and its own at the end.
std::vector<std::string> partsOfScene(const Instance&, const std::string& key);
Status findSceneCycle(const Instance&);
// A scene file may name content that the modules do not define any more. Whoever places the scene says so.
void leaveOutMissing(Instance&);
}
