// Meshes of COLLADA: polygons, strips, fans and lines whose corners pick from separate lists of positions, normals,
// colours and texture coordinates.
#include "Dae.hpp"
#include <haniya/content/Geometry.hpp>
#include <algorithm>
#include <cmath>

namespace haniya::formats::dae {
namespace {
// Values that an <input> gives, `width` numbers for every index.
struct Stream {
    std::vector<float> values;
    std::size_t width = 0, stride = 1, first = 0, count = 0;
    std::vector<std::size_t> parts;  // Which numbers of an element count, those with a named parameter.
    float at(std::size_t index, std::size_t part) const { return part < parts.size() ? values[first + index * stride + parts[part]] : 0; }
};
struct Input {
    const Stream* stream;
    std::size_t offset;
};
struct Corner {
    std::optional<Input> position, normal, color;
    std::map<std::string, Input> uvs;  // By set number.
    std::map<std::string, Input> tangents, bitangents;
    std::size_t stride = 1;
};

struct Builder {
    const File& file;
    const Shown& shown;
    float meters;
    std::map<Node, Stream> streams{};

    const Stream& stream(Node source) {
        const auto [it, added] = streams.try_emplace(source);
        auto& out = it->second;
        if (!added) return out;
        const auto accessor = file.need(file.need(source, "technique_common"), "accessor");
        out.values = file.numbers(file.find(accessor.attribute("source").value(), accessor));
        out.stride = std::max(1u, accessor.attribute("stride").as_uint(1));
        out.first = accessor.attribute("offset").as_ullong(0);
        out.count = accessor.attribute("count").as_ullong(0);
        std::size_t at = 0;
        for (const auto param : accessor.children("param")) {
            if (param.attribute("name") || !param.attribute("sid")) out.parts.push_back(at);
            ++at;
        }
        if (out.parts.empty())
            for (std::size_t i = 0; i < out.stride; ++i) out.parts.push_back(i);
        if (out.parts.back() >= out.stride || (out.count && (out.first > out.values.size() || out.count > (out.values.size() - out.first) / out.stride)))
            fail(ErrorCode::OutOfRange, file.at(accessor), "names more numbers than its array has");
        return out;
    }

    Corner corner(Node primitive) {
        Corner out;
        const auto add = [&](Node input, std::size_t offset, const std::string& set) {
            const std::string_view semantic = input.attribute("semantic").value();
            const auto source = [&] { return Input{&stream(file.find(input.attribute("source").value(), input)), offset}; };
            if (semantic == "POSITION") out.position = source();
            else if (semantic == "NORMAL") out.normal = source();
            else if (semantic == "COLOR" && !out.color) out.color = source();
            else if (semantic == "TEXCOORD") out.uvs.emplace(set, source());
            else if (semantic == "TEXTANGENT") out.tangents.emplace(set, source());
            else if (semantic == "TEXBINORMAL") out.bitangents.emplace(set, source());
        };
        for (const auto input : primitive.children("input")) {
            const auto offset = input.attribute("offset").as_ullong(0);
            require(offset < 65536, file.at(input), "an offset that large cannot be right");
            const std::string set = input.attribute("set").as_string("0");
            out.stride = std::max<std::size_t>(out.stride, offset + 1);
            if (std::string_view(input.attribute("semantic").value()) != "VERTEX") add(input, offset, set);
            else for (const auto each : file.find(input.attribute("source").value(), input).children("input")) add(each, offset, set);
        }
        require(out.position.has_value(), file.at(primitive), "has no positions");
        return out;
    }
};

struct Part {
    render::MeshData mesh{};
    const Corner& with;
    const std::vector<std::string>& sets;
    const int (&take)[2];
    bool colors = false, tangents = false;

    void add(const std::uint32_t* index, base::Vec3 flat, float meters) {
        const auto read = [&](const Input& input, std::size_t part) { return input.stream->at(index[input.offset], part); };
        const auto vec = [&](const Input& input) { return base::Vec3{read(input, 0), read(input, 1), read(input, 2)}; };
        const auto unit = [](base::Vec3 v, base::Vec3 otherwise) { const float size = base::length(v); return size > 0 ? v * (1 / size) : otherwise; };
        mesh.positions.push_back(vec(*with.position) * meters);
        const auto normal = with.normal ? unit(vec(*with.normal), flat) : flat;
        mesh.normals.push_back(normal);
        for (int i = 0; i < 2; ++i) {
            if (take[i] < 0) continue;
            const auto it = with.uvs.find(sets[std::size_t(take[i])]);
            (i ? mesh.uvs1 : mesh.uvs).push_back(it == with.uvs.end() ? render::Vec2{} : render::Vec2{read(it->second, 0), 1 - read(it->second, 1)});
        }
        if (colors) {
            const bool alpha = with.color && with.color->stream->parts.size() > 3;
            mesh.colors.push_back(with.color ? render::Color{toLinear(read(*with.color, 0)), toLinear(read(*with.color, 1)), toLinear(read(*with.color, 2)), alpha ? read(*with.color, 3) : 1} : render::Color{});
        }
        if (tangents) {
            const auto t = unit(vec(with.tangents.begin()->second), {});
            tangents = t != base::Vec3{};
            const bool left = with.bitangents.size() && base::dot(base::cross(normal, t), vec(with.bitangents.begin()->second)) < 0;
            mesh.tangents.push_back({t.x, t.y, t.z, left ? -1.f : 1.f});
        }
    }
};
}

std::vector<std::uint32_t> addMesh(ModelAsset& model, const File& file, const Shown& shown, const std::string& key, float meters, Looks& looks, const Settings& settings,
                                   double& used, std::vector<Loss>& losses) {
    const auto mesh = shown.geometry.child("mesh") ? shown.geometry.child("mesh") : shown.geometry.child("convex_mesh");
    if (!mesh) {
        losses.push_back({key, "is a " + std::string(shown.geometry.first_child().name()) + ", which is left out; convert it to a mesh"});
        return {};
    }
    Builder builder{file, shown, meters};
    // One entry per element such as <triangles>: its corners, the look it wears and its polygons.
    struct Element {
        Node node;
        Corner corner;
        const Materials::Draft* draft;
        bool lines;
    };
    std::vector<Element> elements;
    std::vector<std::string> sets;
    std::set<std::string> ignored;
    bool colors = false;
    for (const auto node : mesh.children()) {
        const std::string_view name = node.name();
        const bool lines = name == "lines" || name == "linestrips";
        if (!lines && name != "triangles" && name != "polylist" && name != "polygons" && name != "tristrips" && name != "trifans") continue;
        if (!node.child("p") && !node.child("ph")) continue;
        const std::string symbol = node.attribute("material").value();
        const auto bound = shown.materials.find(symbol);
        const auto names = shown.sets.find(symbol);
        static const std::map<std::string, std::string> none;
        const auto* draft = looks.of(bound == shown.materials.end() ? Node{} : bound->second, names == shown.sets.end() ? none : names->second);
        elements.push_back({node, builder.corner(node), draft, lines});
        for (const auto& [set, input] : elements.back().corner.uvs)
            if (std::find(sets.begin(), sets.end(), set) == sets.end()) sets.push_back(set);
        colors |= elements.back().corner.color.has_value();
    }
    std::sort(sets.begin(), sets.end(), [](const std::string& a, const std::string& b) { return a.size() != b.size() ? a.size() < b.size() : a < b; });
    std::vector<const Materials::Draft*> slots;
    for (const auto& e : elements) slots.push_back(e.draft);
    int take[2];
    const auto materials = looks.worn.wear(slots, sets, key, take);

    std::vector<std::uint32_t> made;
    for (const bool lines : {false, true}) {
        render::MeshData all;
        MeshAsset out;
        const bool tangents = !lines && std::all_of(elements.begin(), elements.end(), [&](const Element& e) { return e.lines || (!e.corner.tangents.empty() && !e.corner.bitangents.empty()); });
        for (std::size_t i = 0; i < elements.size(); ++i) {
            const auto& e = elements[i];
            if (e.lines != lines) continue;
            const auto stride = e.corner.stride;
            Part part{std::move(all), e.corner, sets, take, colors, tangents && (all.tangents.size() == all.positions.size())};
            const auto first = std::uint32_t(part.mesh.positions.size());
            std::vector<std::uint32_t> index;
            const auto where = file.at(e.node);
            const auto check = [&] {
                if (index.size() % stride) fail(ErrorCode::Corrupt, where, "has an incomplete corner");
                const auto inside = [&](const Input& input) {
                    for (std::size_t c = input.offset; c < index.size(); c += stride)
                        if (index[c] >= input.stream->count) fail(ErrorCode::OutOfRange, where, "names element " + std::to_string(index[c]) + " of " + std::to_string(input.stream->count));
                };
                for (const auto* input : {&e.corner.position, &e.corner.normal, &e.corner.color}) if (*input) inside(**input);
                for (const auto* group : {&e.corner.uvs, &e.corner.tangents, &e.corner.bitangents}) for (const auto& [set, input] : *group) inside(input);
                used += double(index.size() / stride) * 3 * 72;
                afford(settings, where, used);
            };
            const auto place = [&](std::size_t c) {
                const auto& p = *e.corner.position;
                const auto at = index[c * stride + p.offset];
                return base::Vec3{p.stream->at(at, 0), p.stream->at(at, 1), p.stream->at(at, 2)};
            };
            const auto emit = [&](std::initializer_list<std::size_t> corners, base::Vec3 normal) {
                const float size = base::length(normal);
                for (const auto c : corners) part.add(&index[c * stride], size > 0 ? normal * (1 / size) : base::Vec3{0, 1, 0}, meters);
            };
            const auto triangle = [&](std::size_t a, std::size_t b, std::size_t c) { emit({a, b, c}, base::cross(place(b) - place(a), place(c) - place(a))); };
            const auto polygon = [&](std::size_t from, std::size_t count) {
                if (count < 3) return;
                if (count == 3) return triangle(from, from + 1, from + 2);
                std::vector<base::Vec3> ring;
                for (std::size_t c = 0; c < count; ++c) ring.push_back(place(from + c));
                base::Vec3 normal{};
                for (std::size_t c = 0; c < count; ++c) normal = normal + base::cross(ring[c], ring[(c + 1) % count]);
                const auto order = triangulate(ring);
                for (std::size_t t = 0; t < order.size(); t += 3) emit({from + order[t], from + order[t + 1], from + order[t + 2]}, normal);
            };
            const std::string_view name = e.node.name();
            if (name == "polylist") {
                index = file.indices(e.node.child("p"));
                check();
                const auto counts = file.indices(file.need(e.node, "vcount"));
                std::size_t at = 0;
                for (const auto count : counts) {
                    if (count > index.size() / stride - at) fail(ErrorCode::Corrupt, where, "vcount names more corners than there are");
                    polygon(at, count);
                    at += count;
                }
            } else for (const auto child : e.node.children()) {
                const std::string_view kind = child.name();
                if (kind != "p" && kind != "ph") continue;
                if (kind == "ph" && ignored.insert("ph").second) losses.push_back({where, "holes in polygons are filled; triangulate them before exporting"});
                index = file.indices(kind == "ph" ? file.need(child, "p") : child);
                check();
                const auto count = index.size() / stride;
                if (name == "polygons") polygon(0, count);
                else if (name == "triangles") for (std::size_t c = 0; c + 2 < count; c += 3) triangle(c, c + 1, c + 2);
                else if (name == "tristrips") for (std::size_t c = 0; c + 2 < count; ++c) triangle(c, c + 1 + c % 2, c + 2 - c % 2);
                else if (name == "trifans") for (std::size_t c = 1; c + 1 < count; ++c) triangle(0, c, c + 1);
                else for (std::size_t c = 0; c + 1 < count; c += name == "lines" ? 2 : 1) emit({c, c + 1}, {});
            }
            if (!part.tangents) part.mesh.tangents.clear();
            all = std::move(part.mesh);
            const auto count = std::uint32_t(all.positions.size()) - first;
            if (!count) continue;
            all.submeshes.push_back({first, count, std::uint32_t(out.materials.size())});
            out.materials.push_back(materials[i]);
        }
        if (all.positions.empty()) continue;
        if (all.tangents.size() != all.positions.size()) all.tangents.clear();
        weld(all);
        if (lines) all.topology = render::Topology::Lines;
        if (all.submeshes.size() == 1) all.submeshes.clear();
        out.key = lines ? key + "/lines" : key;
        out.name = nameOf(shown.geometry);
        out.data = std::move(all);
        made.push_back(std::uint32_t(model.meshes.size()));
        model.meshes.push_back(std::move(out));
    }
    return made;
}
}
