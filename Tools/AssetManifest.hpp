#pragma once
#include "Graphics/RenderAssets.hpp"
#include "Audio/Mixer.hpp"
#include <set>

namespace haniya {
inline nlohmann::json inspectAssets(const Scene& scene, const std::filesystem::path& file) {
    auto scripts = nlohmann::json::array();
    if (!scene.script.empty()) {
        if (!scene.scriptSource) throw std::invalid_argument("unresolved script: " + scene.script);
        scripts.push_back({{"path",scene.script},{"bytes",scene.scriptSource->size()}});
    }
    auto models = inspectModels(scene,file);
    std::set<std::string> dependencies;
    for (const auto& model : models)
        for (const auto& buffer : model.at("buffers")) dependencies.insert(buffer.get<std::string>());
    auto buffers = nlohmann::json::array();
    for (const auto& name : dependencies) buffers.push_back({{"path",name}});
    return {{"revision",scene.revision},{"textures",inspectTextures(scene,file)},
            {"models",std::move(models)},{"buffers",std::move(buffers)},{"scripts",std::move(scripts)},
            {"sounds",SoundBank(scene,file).manifest()}};
}
}
