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
    const auto file = fs::weakly_canonical(root / assetPath(name));
    const auto relative = file.lexically_relative(root);
    if (relative.empty() || *relative.begin() == ".." || !fs::is_regular_file(file))
        throw std::runtime_error("missing texture or outside scene root: " + name);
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
}

nlohmann::json inspectTextures(const Scene& scene, const fs::path& sceneFile) {
    const auto root = directory(sceneFile);
    std::map<std::string, std::vector<std::string>> references;
    for (const auto& e : scene.entities)
        if (!e.texture.empty()) references[e.texture].push_back(e.id);
    auto result = nlohmann::json::array();
    for (const auto& [name, ids] : references) {
        Bitmap bitmap;
        decode(bitmap, root, name);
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
        if (!inserted) continue;
        auto& sprite = it->second;
        Bitmap bitmap;
        decode(bitmap, root, e.texture);
        auto& image = bitmap.image;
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

bool Textures::hit(const Entity& e, float u, float v) const {
    if (u < 0 || u >= 1 || v < 0 || v >= 1) return false;
    const auto& sprite = sprites_.at(e.texture);
    const int x = int(u * sprite.texture.width), y = int(v * sprite.texture.height);
    return sprite.coverage.at(y * sprite.texture.width + x);
}
}
