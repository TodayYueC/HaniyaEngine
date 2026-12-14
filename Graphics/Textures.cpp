#include "Textures.hpp"
#include "Engine/AssetPath.hpp"
#include "Engine/Formats.hpp"
#include "external/stb_image.h"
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

unsigned le16(const unsigned char* p) {
    return p[0] | (unsigned(p[1]) << 8);
}

bool matches(const std::string& format, const unsigned char* p, unsigned size, int w, int h) {
    if (format == ".png")
        return size >= 45 && !std::memcmp(p, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR",16);
    if (format == ".gif")
        return !std::memcmp(p,"GIF87a",6) || !std::memcmp(p,"GIF89a",6);
    if (format == ".jpg" || format == ".jpeg")
        return !std::memcmp(p,"\xff\xd8\xff",3);
    if (format == ".bmp") {
        if (size < 26 || std::memcmp(p,"BM",2)) return false;
        const unsigned offset = le16(p+10) | (le16(p+12) << 16);
        const unsigned bits = le16(p+14) == 12 ? le16(p+24) : size >= 30 ? le16(p+28) : 0;
        if (!bits || bits > 32 || offset >= size) return false;
        return ((w*1LL*bits+31)/32)*4*h <= size-offset;
    }
    // TGA has no signature. Verify the palette and the complete packet stream:
    // stb otherwise silently fills missing pixel bytes with zero.
    if (format != ".tga" || p[1] > 1) return false;
    const unsigned type = p[2] & ~8u;
    if (type < 1 || type > 3 || (type == 1) != bool(p[1])) return false;
    const unsigned stride = (p[16]+7)/8;
    unsigned pos = 18 + p[0] + p[1]*le16(p+5)*((p[7]+7)/8);
    unsigned left = le16(p+12)*le16(p+14);
    if (!stride || pos >= size || left > 16777216) return false;
    if (!(p[2]&8)) return left*stride <= size-pos;
    while (left) {
        if (pos >= size) return false;
        const unsigned packet = p[pos++], count = (packet&127)+1;
        if (count > left) return false;
        left -= count;
        pos += (packet&128 ? 1 : count)*stride;
    }
    return pos <= size;
}
}

Image loadSpriteImage(const fs::path& file) {
    const auto utf8 = file.filename().u8string();
    const std::string name(utf8.begin(), utf8.end());
    const auto format = imageFormat(name);
    const auto size = fs::file_size(file);
    if (format.empty() || size < 18 || size > 64*1024*1024)
        throw std::runtime_error("invalid image format or file size: " + name);
    std::vector<unsigned char> data(static_cast<std::size_t>(size));
    if (!std::ifstream(file, std::ios::binary).read(reinterpret_cast<char*>(data.data()), data.size()))
        throw std::runtime_error("cannot read texture: " + name);
    const int length = static_cast<int>(size);
    int w, h;
    if (!stbi_info_from_memory(data.data(), length, &w, &h, nullptr))
        throw std::runtime_error("invalid image header: " + name);
    if (format == ".bmp" && h < 0 && h >= -8192) h = -h;
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192 || w*h > 16777216 ||
        !matches(format, data.data(), length, w, h))
        throw std::runtime_error("invalid image or dimensions exceed 8192 / 16 MP: " + name);
    // raylib builds stb with RL_MALLOC/RL_FREE. The single-image API stops at frame one.
    Image image{};
    image.data = stbi_load_from_memory(data.data(), length, &image.width, &image.height, nullptr, STBI_rgb_alpha);
    image.mipmaps = 1;
    image.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    if (!image.data || image.width != w || image.height != h) {
        if (image.data) UnloadImage(image);
        throw std::runtime_error("image decode failed: " + name);
    }
    return image;
}

namespace {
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
        bitmap.image = loadSpriteImage(resolveAsset(root, name));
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
        bitmap.image = loadSpriteImage(resolveAsset(root, e.texture));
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
