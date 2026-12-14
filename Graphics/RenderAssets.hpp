#pragma once
#include "Textures.hpp"

namespace haniya {
nlohmann::json inspectAssets(const Scene& scene, const std::filesystem::path& sceneFile);

// All resources belong to one window/context and must be released before CloseWindow.
class RenderAssets {
public:
    using Usage = Textures::Usage;
    RenderAssets(const Scene& scene, const std::filesystem::path& sceneFile, Usage usage);
    RenderAssets(const RenderAssets&) = delete;
    RenderAssets& operator=(const RenderAssets&) = delete;
    Textures sprites;
    void drawModel(const Entity& entity, Color tint) const;
    double hitDepth(const Entity& entity, Ray ray) const;

private:
    struct GeometryBuffer {
        Mesh mesh{};
        ~GeometryBuffer() { UnloadMesh(mesh); }
    };
    struct Surface {
        Material material{};
        ~Surface() { if (material.maps) UnloadMaterial(material); }
    };
    std::unordered_map<std::string, GeometryBuffer> models_;
    Surface surface_;
};
}
