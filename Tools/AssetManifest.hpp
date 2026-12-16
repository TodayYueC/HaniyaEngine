#pragma once
#include "Engine/AssetInspection.hpp"
#include "Audio/Mixer.hpp"
#include <haniya/assets/Dependencies.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace haniya {
// A scene's own references as entries for the shared dependency reader (C01). The scene's
// directory is the root; `name` is the scene file inside it, so unsaved edits are listed with
// the same fields as the saved file ("entities/<id>/model", "script", "audio/<cue>/path").
inline std::vector<assets::Entry> sceneEntries(const Scene& scene, const std::string& name) {
    using assets::Kind;
    std::vector<assets::Entry> entries;
    for (const auto& e : scene.entities) {
        if (!e.model.empty()) entries.push_back({name, "entities/" + e.id + "/model", e.model, Kind::Model});
        if (!e.texture.empty()) entries.push_back({name, "entities/" + e.id + "/texture", e.texture, Kind::Image});
    }
    if (!scene.script.empty()) entries.push_back({name, "script", scene.script, Kind::Script});
    constexpr const char* cues[] = {"none", "collect", "finish", "hazard"};
    for (std::size_t i = 1; i < scene.audio.size(); ++i)
        if (!scene.audio[i].path.empty())
            entries.push_back({name, "audio/" + std::string(cues[i]) + "/path", scene.audio[i].path, Kind::Sound});
    return entries;
}

// Every input of the scene, read through the rooted, device-free reader. Throws with every
// error, each as "<file>#<field>: <message>", when any input is missing or invalid.
inline assets::Graph sceneDependencies(const Scene& scene, const std::filesystem::path& file) {
    namespace fs = std::filesystem;
    const auto absolute = fs::absolute(file);
    auto opened = assets::SourceRoot::open(absolute.parent_path());
    if (auto* error = std::get_if<base::Error>(&opened)) throw std::runtime_error(error->path + ": " + error->message);
    const auto name = absolute.filename().generic_u8string();
    auto graph = assets::collect(std::get<assets::SourceRoot>(opened), assets::Importers::standard(),
                                 sceneEntries(scene, std::string(name.begin(), name.end())));
    if (!graph.ok()) {
        std::string message;
        for (const auto& error : graph.errors) message += (message.empty() ? "" : "; ") + error.path + ": " + error.message;
        throw std::runtime_error(message);
    }
    return graph;
}

inline nlohmann::json dependencyManifest(const assets::Graph& graph) {
    auto files = nlohmann::json::array();
    for (const auto& [path, node] : graph.nodes)
        files.push_back({{"path", path}, {"kind", assets::kindName(node.kind)}, {"importer", node.importer},
                         {"bytes", node.bytes}});
    auto references = nlohmann::json::array();
    for (const auto& edge : graph.edges)
        references.push_back({{"from", edge.from}, {"field", edge.field}, {"to", edge.to}, {"kind", assets::kindName(edge.kind)}});
    return {{"files", std::move(files)}, {"references", std::move(references)}, {"metadata", graph.metadata()}};
}

// Lists inputs with the shared reader first, then decodes each kind to prove it loads.
// Template copies and packages take their file lists from "dependencies".
inline nlohmann::json inspectAssets(const Scene& scene, const std::filesystem::path& file) {
    const auto graph = sceneDependencies(scene, file);
    auto scripts = nlohmann::json::array();
    if (!scene.script.empty()) {
        if (!scene.scriptSource) throw std::invalid_argument("unresolved script: " + scene.script);
        scripts.push_back({{"path",scene.script},{"bytes",scene.scriptSource->size()}});
    }
    auto buffers = nlohmann::json::array();
    for (const auto& name : graph.files(assets::Kind::Buffer)) buffers.push_back({{"path",name}});
    auto models = inspectModels(scene,file);
    for (auto& model : models) {
        std::set<std::string> used;
        for (const auto& edge : graph.references(model.at("path").get<std::string>()))
            if (edge.kind == assets::Kind::Buffer) used.insert(edge.to);
        model["buffers"] = used;
    }
    return {{"revision",scene.revision},{"textures",inspectTextures(scene,file)},
            {"models",std::move(models)},{"buffers",std::move(buffers)},{"scripts",std::move(scripts)},
            {"sounds",SoundBank(scene,file).manifest()},{"dependencies",dependencyManifest(graph)}};
}
}
