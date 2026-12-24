#pragma once
// Models as a project loads them, what they look like, and glTF files put together by hand.
#include "FormatSupport.hpp"
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>

namespace modeltest {
using namespace formattest;
using base::Vec3;
using content::ModelAsset;
using Files = std::map<std::string, std::string>;
constexpr float pi = std::numbers::pi_v<float>;

inline bool near(float a, float b, float within = 1e-4f) { return std::abs(a - b) <= within; }
inline bool near(Vec3 a, Vec3 b, float within = 1e-4f) { return near(a.x, b.x, within) && near(a.y, b.y, within) && near(a.z, b.z, within); }
inline std::string say(Vec3 v) { return std::to_string(v.x) + " " + std::to_string(v.y) + " " + std::to_string(v.z); }

struct Read {
    ModelAsset model;
    std::vector<content::Loss> losses;
    const content::NodeAsset& node(const std::string& name) const {
        for (const auto& n : model.nodes) if (n.name == name) return n;
        throw std::runtime_error("no node " + name);
    }
    const content::MaterialAsset& material(const std::string& name) const {
        for (const auto& m : model.materials) if (m.name == name) return m;
        throw std::runtime_error("no material " + name);
    }
    const ImageAsset& picture(const content::MaterialAsset& m, const std::string& role) const {
        for (const auto& t : m.textures) if (t.role == role) return model.images.at(t.image);
        throw std::runtime_error(m.name + " has no " + role);
    }
    bool lost(const std::string& what) const {
        for (const auto& l : losses) if ((l.where + ": " + l.what).find(what) != std::string::npos) return true;
        return false;
    }
};
inline Loaded import(const std::string& path, const Files& files, const Options& options = {}) { return load(files, path, options, "asset.model"); }
inline Read good(const std::string& path, const Files& files, const Options& options = {}) {
    auto loaded = import(path, files, options);
    check(bool(loaded.value), path + ": " + loaded.error.path + ": " + loaded.error.message);
    return {std::get<ModelAsset>(*loaded.value), loaded.losses};
}
// What a model looks like whichever way it is cut into triangles and nodes.
struct Shape {
    double area = 0;
    Vec3 centre{}, low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
};
inline Shape shapeOf(const ModelAsset& m) {
    Shape out;
    std::vector<base::Affine> world;
    for (const auto& n : m.nodes) {
        world.push_back(n.parent < 0 ? n.local : world[std::size_t(n.parent)] * n.local);
        for (const auto i : n.meshes) {
            const auto& d = m.meshes[i].data;
            for (std::size_t k = 0; d.topology == render::Topology::Triangles && k < d.indices.size(); k += 3) {
                Vec3 p[3];
                for (std::size_t j = 0; j < 3; ++j) p[j] = world.back().point(d.positions[d.indices[k + j]]);
                const auto across = base::cross(p[1] - p[0], p[2] - p[0]);
                const float area = base::length(across) / 2;
                out.area += area;
                for (const auto& q : p) {
                    out.centre = out.centre + q * (area / 3);
                    out.low = {std::min(out.low.x, q.x), std::min(out.low.y, q.y), std::min(out.low.z, q.z)};
                    out.high = {std::max(out.high.x, q.x), std::max(out.high.y, q.y), std::max(out.high.z, q.z)};
                }
                const auto& a = d.positions;
                const auto local = base::cross(a[d.indices[k + 1]] - a[d.indices[k]], a[d.indices[k + 2]] - a[d.indices[k]]);
                check(base::dot(local, d.normals[d.indices[k]]) >= 0, "a triangle faces the way its normals point");
            }
        }
    }
    out.centre = out.centre * float(1 / out.area);
    return out;
}
inline std::array<int, 4> texel(const ImageAsset& image, std::uint32_t x, std::uint32_t y) {
    const auto* p = &image.texture.pixels.at((std::size_t(y) * image.texture.width + x) * 4);
    return {p[0], p[1], p[2], p[3]};
}

template<class T> std::string raw(std::initializer_list<T> values) {
    std::string out(values.size() * sizeof(T), '\0');
    std::memcpy(out.data(), std::data(values), out.size());
    return out;
}
inline std::string base64(std::string_view bytes) {
    static constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        std::uint32_t v = 0;
        for (std::size_t k = 0; k < 3; ++k) v = v << 8 | (i + k < bytes.size() ? static_cast<unsigned char>(bytes[i + k]) : 0u);
        for (std::size_t k = 0; k < 4; ++k) out += i + k > bytes.size() ? '=' : digits[v >> (18 - 6 * k) & 63];
    }
    return out;
}
// Joins pieces into one buffer with a view and an accessor each.
struct Buffer {
    std::string bytes, views, accessors;
    int count = 0;
    int add(const std::string& data, int items, int component, const std::string& type, const std::string& more = {}) {
        while (bytes.size() % 4) bytes += '\0';
        const std::string comma = count ? "," : "";
        views += comma + R"({"buffer":0,"byteOffset":)" + std::to_string(bytes.size()) + R"(,"byteLength":)" + std::to_string(data.size()) + "}";
        accessors += comma + R"({"bufferView":)" + std::to_string(count) + R"(,"count":)" + std::to_string(items) + R"(,"componentType":)" +
                     std::to_string(component) + R"(,"type":")" + type + "\"" + more + "}";
        bytes += data;
        return count++;
    }
    std::string json(const std::string& rest, const std::string& uri = {}) const {
        return R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":)" + std::to_string(bytes.size()) + (uri.empty() ? "" : R"(,"uri":")" + uri + "\"") +
               R"(}],"bufferViews":[)" + views + R"(],"accessors":[)" + accessors + "]," + rest + "}";
    }
    std::string embedded(const std::string& rest) const { return json(rest, "data:application/octet-stream;base64," + base64(bytes)); }
};
inline std::string glb(std::string json, std::string bin) {
    while (json.size() % 4) json += ' ';
    while (bin.size() % 4) bin += '\0';
    const auto word = [](std::uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); };
    return "glTF" + word(2) + word(std::uint32_t(28 + json.size() + bin.size())) + word(std::uint32_t(json.size())) + "JSON" + json +
           word(std::uint32_t(bin.size())) + std::string("BIN\0", 4) + bin;
}
}
