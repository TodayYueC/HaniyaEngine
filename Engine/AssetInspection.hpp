#pragma once
#include "Scene.hpp"
#include <memory>

namespace haniya {
// Contiguous RGBA8 pixels (first frame for GIF), owned by the CPU decoder.
struct SpriteImage {
    struct FreePixels {
        void operator()(unsigned char* pixels) const noexcept;
    };
    std::unique_ptr<unsigned char[], FreePixels> pixels;
    int width = 0, height = 0;
};

SpriteImage decodeSpriteImage(const std::filesystem::path& file);
void checkSpriteGrid(const Entity& entity, int width, int height);
nlohmann::json inspectTextures(const Scene& scene, const std::filesystem::path& sceneFile);
nlohmann::json inspectModels(const Scene& scene, const std::filesystem::path& sceneFile);
}
