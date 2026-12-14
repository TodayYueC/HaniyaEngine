#include "Textures.hpp"
#include "Engine/AssetPath.hpp"
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>

namespace haniya {
namespace {
namespace fs = std::filesystem;
struct Bitmap {
    Image image{};
    Bitmap() = default;
    Bitmap(const Bitmap&) = delete;
    ~Bitmap() { if (image.data) UnloadImage(image); }
};

unsigned bigEndian(const unsigned char* p) {
    return unsigned(p[0]) << 24 | unsigned(p[1]) << 16 | unsigned(p[2]) << 8 | p[3];
}

void decode(Bitmap& bitmap, const fs::path& root, const std::string& name) {
    const auto file = resolveAsset(root, name);
    const auto size = fs::file_size(file);
    if (size < 33 || size > 64*1024*1024)
        throw std::runtime_error("invalid PNG file size: " + name);
    std::vector<unsigned char> data(static_cast<std::size_t>(size));
    if (!std::ifstream(file, std::ios::binary).read(reinterpret_cast<char*>(data.data()), data.size()))
        throw std::runtime_error("cannot read texture: " + name);
    const auto w = bigEndian(data.data()+16), h = bigEndian(data.data()+20);
    if (std::memcmp(data.data(), "\x89PNG\r\n\x1a\n\0\0\0\rIHDR",16) ||
        !w || !h || w > 8192 || h > 8192 || w*h > 16777216)
        throw std::runtime_error("invalid PNG or dimensions exceed 8192 / 16 MP: " + name);
    bitmap.image = LoadImageFromMemory(".png", data.data(), static_cast<int>(size));
    auto& image = bitmap.image;
    if (!IsImageValid(image) || image.width != int(w) || image.height != int(h))
        throw std::runtime_error("PNG decode failed: " + name);
    ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    if (!image.data || image.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
        throw std::runtime_error("RGBA conversion failed: " + name);
}

fs::path directory(const fs::path& file) {
    return fs::canonical(fs::absolute(file).parent_path());
}

void checkGrid(const Entity& e, int width, int height) {
    if (!e.animation) return;
    const auto& sheet = *e.animation;
    if (!sheet.columns || !sheet.rows || width % sheet.columns || height % sheet.rows)
        throw std::invalid_argument(e.id + ": animation grid does not divide " + e.texture);
}
}

nlohmann::json inspectTextures(const Scene& scene, const fs::path& sceneFile) {
    const auto root = directory(sceneFile);
    std::map<std::string, std::vector<const Entity*>> references;
    for (const auto& e : scene.entities)
        if (!e.texture.empty()) references[e.texture].push_back(&e);
    auto result = nlohmann::json::array();
    for (const auto& [name, entities] : references) {
        Bitmap bitmap;
        decode(bitmap, root, name);
        std::vector<std::string> ids;
        for (const auto* e : entities) {
            checkGrid(*e, bitmap.image.width, bitmap.image.height);
            ids.push_back(e->id);
        }
        result.push_back({{"path",name}, {"entities",ids}, {"width",bitmap.image.width},
                          {"height",bitmap.image.height}, {"rgbaBytes",bitmap.image.width*bitmap.image.height*4}});
    }
    return result;
}

Textures::Textures(const Scene& scene, const fs::path& sceneFile, Usage usage) {
    const auto root = directory(sceneFile);
    for (const auto& e : scene.entities) {
        if (e.texture.empty()) continue;
        auto [it, inserted] = sprites_.try_emplace(e.texture);
        auto& sprite = it->second;
        if (!inserted) {
            checkGrid(e, sprite.texture.width, sprite.texture.height);
            continue;
        }
        Bitmap bitmap;
        decode(bitmap, root, e.texture);
        auto& image = bitmap.image;
        checkGrid(e, image.width, image.height);
        if (usage != Usage::Game) {
            const auto count = image.width * image.height;
            auto* pixels = static_cast<Color*>(image.data);
            if (usage == Usage::Editor) sprite.coverage.reserve(count);
            for (int i = 0; i < count; ++i) {
                const bool visible = pixels[i].a != 0;
                if (usage == Usage::Editor) sprite.coverage.push_back(visible);
                else pixels[i] = visible ? WHITE : BLANK;
            }
        }
        sprite.texture = LoadTextureFromImage(image);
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
