// Wavefront OBJ. Read here rather than by a library so that every error names its line and lines and
// points keep their material; polygons go through the shared earcut.
#include "Text.hpp"
#include <haniya/assets/Wavefront.hpp>
#include <haniya/content/Geometry.hpp>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>

namespace haniya::importers {
namespace {
constexpr std::uint32_t none = UINT32_MAX;
struct Corner {
    std::uint32_t v = none, vt = none, vn = none;
    std::int64_t smooth = 0;  // Without vn: the smoothing group, or -1 - face for a flat face.
    bool operator==(const Corner&) const = default;
};
struct CornerHash {
    std::size_t operator()(const Corner& c) const noexcept {
        std::uint64_t h = c.v;
        for (const std::uint64_t part : {std::uint64_t(c.vt), std::uint64_t(c.vn), std::uint64_t(c.smooth)})
            h = (h ^ part) * 0x9E3779B97F4A7C15ull ^ (h >> 29);
        return std::size_t(h);
    }
};

// Everything drawn with one material and topology inside one object or group.
struct Batch {
    std::vector<Corner> corners;
};
struct Part {
    std::string name;
    std::map<std::pair<render::Topology, std::uint32_t>, Batch> batches;
};

struct Reader {
    const Source& source;
    const Settings& settings;
    std::vector<Loss>& losses;
    ModelAsset model;
    std::vector<base::Vec3> positions, normals;
    std::vector<render::Vec2> uvs;
    std::vector<render::Color> colors;  // Empty until a vertex has one.
    std::vector<Part> parts;
    std::map<std::string, std::size_t> partNames;
    std::map<std::string, std::uint32_t> materials;
    std::map<std::pair<std::uint32_t, std::int64_t>, base::Vec3> smoothed;
    std::set<std::string> ignored;
    std::string object;
    std::size_t part = 0;
    std::optional<std::uint32_t> material;
    std::int64_t smooth = 0, faces = 0;
    std::size_t corners = 0;

    void select(std::string name) {
        const auto [it, added] = partNames.emplace(name, parts.size());
        if (added) parts.push_back({std::move(name), {}});
        part = it->second;
    }

    std::uint32_t plain(const std::string& name) {
        const auto [it, added] = materials.emplace(name, std::uint32_t(model.materials.size()));
        if (added) {
            MaterialAsset fallback;
            fallback.key = name.empty() ? "defaultMaterial" : "material/" + name;
            fallback.name = name;
            model.materials.push_back(std::move(fallback));
        }
        return it->second;
    }

    template<class T>
    std::uint32_t index(const Line& line, std::string_view word, const std::vector<T>& of, const char* what) {
        std::int64_t i = 0;
        const auto result = std::from_chars(word.data(), word.data() + word.size(), i);
        if (result.ec != std::errc{} || result.ptr != word.data() + word.size() || !i)
            fail(ErrorCode::Corrupt, line.where(), "invalid index '" + std::string(word) + "'");
        const auto count = std::int64_t(of.size());
        if (i > count || i < -count)
            fail(ErrorCode::OutOfRange, line.where(), std::string(what) + " " + std::to_string(i) + " does not exist; " + std::to_string(count) + " read so far");
        const auto at = i < 0 ? count + i : i - 1;
        if (at >= std::int64_t(none)) fail(ErrorCode::OutOfRange, line.where(), std::string(what) + " " + std::to_string(i) + " is more than 32-bit indices can name");
        return std::uint32_t(at);
    }

    // Everything read so far counts, not only the faces.
    void budget(const Line& line) const {
        constexpr std::size_t node = 4 * sizeof(void*);  // What a map adds to each value.
        const double bytes = double(positions.size() + normals.size()) * sizeof(base::Vec3) + double(uvs.size()) * sizeof(render::Vec2) +
                             double(colors.size()) * sizeof(render::Color) + double(corners) * sizeof(Corner) +
                             double(smoothed.size()) * (sizeof(decltype(smoothed)::value_type) + node);
        if (bytes > double(settings.limit.bytes)) afford(settings, line.where(), bytes);
    }

    Corner corner(const Line& line, std::string_view word) {
        Corner c;
        const auto first = word.find('/');
        c.v = index(line, word.substr(0, first), positions, "vertex");
        if (first == word.npos) return c;
        word.remove_prefix(first + 1);
        const auto second = word.find('/');
        if (const auto uv = word.substr(0, second); !uv.empty()) c.vt = index(line, uv, uvs, "texture vertex");
        if (second != word.npos && second + 1 < word.size()) c.vn = index(line, word.substr(second + 1), normals, "normal");
        return c;
    }

    void primitive(const Line& line, render::Topology topology) {
        std::vector<Corner> ring;
        for (std::size_t i = 1; i < line.words.size(); ++i) ring.push_back(corner(line, line.words[i]));
        const std::size_t least = topology == render::Topology::Triangles ? 3 : topology == render::Topology::Lines ? 2 : 1;
        if (ring.size() < least)
            fail(ErrorCode::Corrupt, line.where(), std::string(line.words[0]) + " needs at least " + std::to_string(least) + " vertices");
        if (parts.empty()) select({});
        auto& out = parts[part].batches[{topology, material ? *material : plain({})}].corners;
        const auto before = out.size();
        if (topology == render::Topology::Points) {
            out.insert(out.end(), ring.begin(), ring.end());
        } else if (topology == render::Topology::Lines) {
            for (std::size_t i = 1; i < ring.size(); ++i) out.insert(out.end(), {ring[i - 1], ring[i]});
        } else {
            std::vector<base::Vec3> outline;
            for (const auto& c : ring) outline.push_back(positions[std::size_t(c.v)]);
            const auto triangles = triangulate(outline);
            ++faces;
            for (auto& c : ring)
                if (c.vn == none) c.smooth = smooth ? smooth : -faces;
            for (std::size_t i = 0; i < triangles.size(); i += 3) {
                const auto a = outline[triangles[i]], b = outline[triangles[i + 1]], d = outline[triangles[i + 2]];
                const auto normal = base::cross(b - a, d - a);
                for (std::size_t k = 0; k < 3; ++k) {
                    const auto& c = ring[triangles[i + k]];
                    if (c.vn == none) {
                        auto& sum = smoothed[{c.v, c.smooth}];
                        sum = sum + normal;
                    }
                    out.push_back(c);
                }
            }
        }
        corners += out.size() - before;
        budget(line);
    }

    void statement(const Line& line) {
        const auto op = line.words[0];
        if (op == "v") {
            positions.push_back({numberAt<float>(line, 1), numberAt<float>(line, 2), numberAt<float>(line, 3)});
            if (line.words.size() >= 7) {
                colors.resize(positions.size());
                const auto from = line.words.size() >= 8 ? 5u : 4u;  // An optional weight comes first.
                colors.back() = {linearChannel(numberAt<float>(line, from)), linearChannel(numberAt<float>(line, from + 1)),
                                 linearChannel(numberAt<float>(line, from + 2)), 1};
            }
            budget(line);
        } else if (op == "vt") {
            uvs.push_back({numberAt<float>(line, 1), line.words.size() > 2 ? 1 - numberAt<float>(line, 2) : 1});
            budget(line);
        } else if (op == "vn") {
            normals.push_back({numberAt<float>(line, 1), numberAt<float>(line, 2), numberAt<float>(line, 3)});
            budget(line);
        } else if (op == "f" || op == "fo") {
            primitive(line, render::Topology::Triangles);
        } else if (op == "l") {
            primitive(line, render::Topology::Lines);
        } else if (op == "p") {
            primitive(line, render::Topology::Points);
        } else if (op == "o") {
            object = line.rest();
            select(object);
        } else if (op == "g") {
            const std::string group(line.rest());
            select(object.empty() || group.empty() ? (group.empty() ? object : group) : object + "/" + group);
        } else if (op == "s") {
            const auto group = line.words.size() > 1 ? line.words[1] : "off";
            smooth = group == "off" || group == "0" ? 0 : group == "on" ? 1 : numberAt<std::int64_t>(line, 1);
        } else if (op == "usemtl") {
            const std::string name(line.rest());
            if (const auto it = materials.find(name); it != materials.end()) material = it->second;
            else {
                losses.push_back({line.where(), "material '" + name + "' is not in any material library; using plain white"});
                material = plain(name);
            }
        } else if (op == "mtllib") {
            for (const auto& name : assets::libraryNames(line.words)) {
                std::string path;
                try {
                    path = take(assets::resolve(source.path, name));
                    const auto text = take(source.file(path));
                    readMtl(source, path, text, settings, losses, model, materials);
                } catch (const Error& e) {
                    fail(e.code, line.where(), name + ": " + e.message);
                }
            }
        } else if (ignored.insert(std::string(op)).second) {
            losses.push_back({line.where(), "'" + std::string(op) + "' statements are not used"});
        }
    }

    void build() {
        // At most one vertex per corner, so this covers both the vertices and the indices of a mesh.
        require(corners < none, "faces", "more corners than 32-bit indices can name", ErrorCode::OutOfRange);
        if (!colors.empty()) colors.resize(positions.size());
        std::set<std::string> keys;
        for (const auto& p : parts) {
            if (p.batches.empty()) continue;
            NodeAsset node;
            node.name = p.name;
            for (const auto topology : {render::Topology::Triangles, render::Topology::Lines, render::Topology::Points}) {
                MeshAsset mesh;
                mesh.name = p.name;
                mesh.data.topology = topology;
                std::unordered_map<Corner, std::uint32_t, CornerHash> seen;
                bool textured = false;
                for (const auto& [key, batch] : p.batches) {
                    if (key.first != topology) continue;
                    for (const auto& c : batch.corners) textured |= c.vt != none;
                }
                for (const auto& [key, batch] : p.batches) {
                    if (key.first != topology || batch.corners.empty()) continue;
                    const auto first = std::uint32_t(mesh.data.indices.size());
                    for (const auto& c : batch.corners) {
                        const auto [it, added] = seen.emplace(c, std::uint32_t(mesh.data.positions.size()));
                        if (added) vertex(mesh.data, c, textured);
                        mesh.data.indices.push_back(it->second);
                    }
                    mesh.data.submeshes.push_back({first, std::uint32_t(batch.corners.size()), std::uint32_t(mesh.materials.size())});
                    mesh.materials.push_back(key.second);
                }
                if (mesh.data.indices.empty()) continue;
                if (mesh.data.submeshes.size() == 1) mesh.data.submeshes.clear();
                mesh.key = "mesh/" + (p.name.empty() ? std::string("#0") : p.name);
                if (topology != render::Topology::Triangles) mesh.key += topology == render::Topology::Lines ? "/lines" : "/points";
                node.meshes.push_back(std::uint32_t(model.meshes.size()));
                model.meshes.push_back(std::move(mesh));
            }
            if (node.meshes.empty()) continue;
            node.key = "node/" + (p.name.empty() ? std::string("#0") : p.name);
            model.nodes.push_back(std::move(node));
        }
        require(!model.meshes.empty(), "faces", "the file draws nothing");
    }

    void vertex(render::MeshData& mesh, const Corner& c, bool textured) {
        mesh.positions.push_back(positions[std::size_t(c.v)]);
        if (!colors.empty()) mesh.colors.push_back(colors[std::size_t(c.v)]);
        if (textured) mesh.uvs.push_back(c.vt == none ? render::Vec2{} : uvs[std::size_t(c.vt)]);
        base::Vec3 normal{0, 1, 0};
        if (c.vn != none) normal = normals[std::size_t(c.vn)];
        else if (const auto it = smoothed.find({c.v, c.smooth}); it != smoothed.end()) normal = it->second;
        const float size = base::length(normal);
        mesh.normals.push_back(size > 0 ? normal * (1 / size) : base::Vec3{0, 1, 0});
    }
};
}

ModelAsset readObj(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    require(source.bytes.find('\0') == source.bytes.npos, "text", "the file is not text");
    Reader reader{source, settings, losses, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, 0, {}, 0, 0, 0};
    eachLine(source.bytes, [&](const Line& line) { reader.statement(line); });
    reader.build();
    if (auto error = normalize(reader.model, settings.scale, settings.origin)) throw *error;
    return std::move(reader.model);
}
}
