#pragma once
#include "Graphics/RenderAssets.hpp"
#include "Audio/Mixer.hpp"

namespace haniya {
inline nlohmann::json inspectAssets(const Scene& scene, const std::filesystem::path& file) {
    auto scripts = nlohmann::json::array();
    if (!scene.script.empty()) {
        if (!scene.scriptSource) throw std::invalid_argument("unresolved script: " + scene.script);
        scripts.push_back({{"path",scene.script},{"bytes",scene.scriptSource->size()}});
    }
    return {{"revision",scene.revision},{"textures",inspectTextures(scene,file)},
            {"models",inspectModels(scene,file)},{"scripts",std::move(scripts)},
            {"sounds",SoundBank(scene,file).manifest()}};
}
}
