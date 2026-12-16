#include "Textures.hpp"
#include "Engine/AssetInspection.hpp"
#include "Engine/AssetPath.hpp"
#include <cmath>
#include <cstring>
#include <new>
#include <stdexcept>

namespace haniya {
namespace {
namespace fs = std::filesystem;

// Borrow the decoder's pixels only for synchronous upload.
Image imageView(const SpriteImage& image) {
    return {image.pixels.get(), image.width, image.height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
}
}

Image loadSpriteImage(const fs::path& file) {
    const auto image = decodeSpriteImage(file);
    // The browser can resize and unload this image with raylib.
    const auto bytes = unsigned(image.width * image.height) * 4u;
    auto* pixels = MemAlloc(bytes);
    if (!pixels) throw std::bad_alloc();
    std::memcpy(pixels, image.pixels.get(), bytes);
    return {pixels, image.width, image.height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
}

Textures::Textures(const Scene& scene, const fs::path& sceneFile, Usage usage) {
    const auto root = fs::canonical(fs::absolute(sceneFile).parent_path());
    for (const auto& e : scene.entities) {
        if (e.texture.empty()) continue;
        auto [it, inserted] = sprites_.try_emplace(e.texture);
        auto& sprite = it->second;
        if (!inserted) {
            checkSpriteGrid(e, sprite.texture.width, sprite.texture.height);
            continue;
        }
        auto image = decodeSpriteImage(resolveAsset(root, e.texture));
        checkSpriteGrid(e, image.width, image.height);
        if (usage != Usage::Game) {
            const auto count = image.width * image.height;
            if (usage == Usage::Editor) sprite.coverage.reserve(count);
            for (int i = 0; i < count; ++i) {
                auto* pixel = image.pixels.get() + 4*i;
                const bool visible = pixel[3] != 0;
                if (usage == Usage::Editor) sprite.coverage.push_back(visible);
                else std::memset(pixel, visible ? 255 : 0, 4);
            }
        }
        sprite.texture = LoadTextureFromImage(imageView(image));
        if (!IsTextureValid(sprite.texture)) throw std::runtime_error("texture upload failed: " + e.texture);
        SetTextureFilter(sprite.texture, TEXTURE_FILTER_POINT);
    }
}

Texture2D Textures::get(const Entity& e) const {
    return sprites_.at(e.texture).texture;
}

Rectangle Textures::source(const Entity& e, Texture2D texture) {
    if (!e.animation) return {0,0,float(texture.width),float(texture.height)};
    const auto columns = e.animation->columns;
    const float w = float(texture.width / columns), h = float(texture.height / e.animation->rows);
    return {w*(e.pose.frame % columns), h*(e.pose.frame / columns), e.pose.flipped ? -w : w, h};
}

bool Textures::hit(const Entity& e, float u, float v) const {
    if (u < 0 || u >= 1 || v < 0 || v >= 1) return false;
    const auto& sprite = sprites_.at(e.texture);
    const auto r = source(e,sprite.texture);
    const int localX = int(u * std::abs(r.width));
    const int x = int(r.x) + (r.width < 0 ? int(-r.width)-1-localX : localX);
    const int y = int(r.y) + int(v * r.height);
    return sprite.coverage.at(y * sprite.texture.width + x);
}
}
