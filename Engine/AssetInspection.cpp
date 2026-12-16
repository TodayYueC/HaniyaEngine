#include "AssetInspection.hpp"
#include "AssetPath.hpp"
#include "Model.hpp"
#include <stb_image.h>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>

namespace haniya {
namespace {
namespace fs = std::filesystem;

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

void SpriteImage::FreePixels::operator()(unsigned char* pixels) const noexcept {
    stbi_image_free(pixels);
}

SpriteImage decodeSpriteImage(const fs::path& file) {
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
    SpriteImage image;
    image.pixels.reset(stbi_load_from_memory(data.data(), length, &image.width, &image.height, nullptr, STBI_rgb_alpha));
    if (!image.pixels || image.width != w || image.height != h)
        throw std::runtime_error("image decode failed: " + name);
    return image;
}

void checkSpriteGrid(const Entity& e, int width, int height) {
    if (!e.animation) return;
    const auto& sheet = *e.animation;
    if (!sheet.columns || !sheet.rows || width % sheet.columns || height % sheet.rows)
        throw std::invalid_argument(e.id + ": animation grid does not divide " + e.texture);
}

nlohmann::json inspectTextures(const Scene& scene, const fs::path& sceneFile) {
    const auto root = fs::canonical(fs::absolute(sceneFile).parent_path());
    std::map<std::string, std::vector<const Entity*>> references;
    for (const auto& e : scene.entities)
        if (!e.texture.empty()) references[e.texture].push_back(&e);
    auto result = nlohmann::json::array();
    for (const auto& [name, entities] : references) {
        const auto image = decodeSpriteImage(resolveAsset(root, name));
        std::vector<std::string> ids;
        for (const auto* e : entities) {
            checkSpriteGrid(*e, image.width, image.height);
            ids.push_back(e->id);
        }
        result.push_back({{"path",name}, {"entities",ids}, {"width",image.width},
                          {"height",image.height}, {"rgbaBytes",image.width*image.height*4}});
    }
    return result;
}

nlohmann::json inspectModels(const Scene& scene, const fs::path& sceneFile) {
    auto models = nlohmann::json::array();
    const auto root = fs::canonical(fs::absolute(sceneFile).parent_path());
    std::map<std::string, std::vector<std::string>> references;
    for (const auto& e : scene.entities)
        if (!e.model.empty()) references[e.model].push_back(e.id);
    for (const auto& [path, ids] : references) {
        const auto geometry = loadGeometry(resolveAsset(root,path));
        auto buffers = nlohmann::json::array();
        const auto prefix = path.substr(0,path.find_last_of('/')+1);
        for (const auto& uri : geometry.dependencies)
            buffers.push_back(prefix+uri);
        models.push_back({{"path",path}, {"entities",ids}, {"sourceSize",geometry.sourceSize},
                          {"triangles",geometry.vertices.size()/3},{"buffers",std::move(buffers)}});
    }
    return models;
}
}
