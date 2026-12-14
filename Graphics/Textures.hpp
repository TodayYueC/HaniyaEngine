#pragma once
#include "Engine/Scene.hpp"
#include "raylib.h"
#include <unordered_map>

namespace haniya {
// CPU-only RGBA8 image (first GIF frame). Caller must UnloadImage.
Image loadSpriteImage(const std::filesystem::path& file);

// Decodes each referenced file once. No OpenGL context required.
nlohmann::json inspectTextures(const Scene& scene, const std::filesystem::path& sceneFile);

class Textures {
public:
    enum class Usage { Game, Editor, IdMask };
    Textures(const Scene& scene, const std::filesystem::path& sceneFile, Usage usage);
    Textures(const Textures&) = delete;
    Textures& operator=(const Textures&) = delete;
    Texture2D get(const Entity& entity) const;
    static Rectangle source(const Entity& entity, Texture2D texture);
    bool hit(const Entity& entity, float u, float v) const;

private:
    struct Sprite {
        Texture2D texture{};
        std::vector<bool> coverage;
        ~Sprite() { if (texture.id) UnloadTexture(texture); }
    };
    std::unordered_map<std::string, Sprite> sprites_;
};
}
