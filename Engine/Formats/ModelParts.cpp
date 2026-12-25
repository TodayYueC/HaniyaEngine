#include "ModelParts.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace haniya::formats {
std::string Keys::add(std::string_view kind, std::string_view name, std::size_t index) {
    std::string key(kind);
    key += '/';
    if (name.empty()) key += '#', key += std::to_string(index);
    else key += name;
    if (!used_.insert(key).second) {
        key += '#', key += std::to_string(index);
        used_.insert(key);
    }
    return key;
}

std::vector<std::string> placesOf(std::string_view name) {
    std::string path(name);
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.starts_with("file://")) path.erase(0, 7);
    while (path.starts_with("./")) path.erase(0, 2);
    std::vector<std::string> out;
    const auto add = [&](std::string place) {
        if (std::find(out.begin(), out.end(), place) == out.end()) out.push_back(std::move(place));
    };
    if (path.empty()) return out;
    if (path[0] != '/' && path.find(':') == path.npos) add(path);
    const auto last = path.substr(path.find_last_of("/:") + 1);
    if (last.empty()) return out;
    for (const char* folder : {"", "textures/", "Textures/", "../textures/", "../Textures/"}) add(folder + last);
    return out;
}

std::vector<std::string> placesOf(std::string_view from, std::string_view name) {
    std::vector<std::string> out;
    for (const auto& place : placesOf(name)) {
        auto path = assets::resolve(from, place);
        if (auto* inside = std::get_if<std::string>(&path)) out.push_back(std::move(*inside));
    }
    return out;
}

void weld(render::MeshData& mesh, std::vector<std::uint32_t>* from) {
    const auto count = mesh.positions.size();
    require(count < UINT32_MAX, "mesh", "more corners than 32-bit indices can name", ErrorCode::OutOfRange);
    const auto same = [&](std::uint32_t a, std::uint32_t b) {
        const auto equal = [&](const auto& values) { return values.empty() || std::memcmp(&values[a], &values[b], sizeof(values[a])) == 0; };
        return equal(mesh.positions) && equal(mesh.normals) && equal(mesh.uvs) && equal(mesh.uvs1) && equal(mesh.colors) && equal(mesh.tangents) && (!from || (*from)[a] == (*from)[b]);
    };
    const auto hash = [&](std::uint32_t at) {
        std::uint64_t h = 0;
        const auto mix = [&](const auto& values) {
            if (values.empty()) return;
            std::uint32_t words[sizeof(values[0]) / 4];
            std::memcpy(words, &values[at], sizeof words);
            for (const auto word : words) h = (h ^ word) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
        };
        mix(mesh.positions), mix(mesh.normals), mix(mesh.uvs), mix(mesh.uvs1), mix(mesh.colors), mix(mesh.tangents);
        if (from) mix(*from);
        return std::size_t(h);
    };
    std::unordered_map<std::uint32_t, std::uint32_t, decltype(hash), decltype(same)> first(count / 2, hash, same);
    std::vector<std::uint32_t> kept;
    mesh.indices.resize(count);
    // Vertices stay where they are until every one has been compared.
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto [it, added] = first.emplace(i, std::uint32_t(kept.size()));
        if (added) kept.push_back(i);
        mesh.indices[i] = it->second;
    }
    const auto pack = [&](auto& values) {
        if (values.empty()) return;
        for (std::size_t i = 0; i < kept.size(); ++i) values[i] = values[kept[i]];
        values.resize(kept.size());
        values.shrink_to_fit();
    };
    pack(mesh.positions), pack(mesh.normals), pack(mesh.uvs), pack(mesh.uvs1), pack(mesh.colors), pack(mesh.tangents);
    if (from) pack(*from);
}

render::TextureUv uvFrom(double a, double b, double c, double d, double e, double f, bool& straight) {
    // The engine counts rows from the top, on both sides of the matrix.
    const double a2 = a, b2 = -b, c2 = -c, d2 = d, e2 = e + c, f2 = 1 - f - d;
    // KHR_texture_transform: columns (sx cos, -sx sin) and (sy sin, sy cos).
    render::TextureUv uv;
    const double sx = std::hypot(a2, b2), angle = sx > 0 ? std::atan2(-b2, a2) : std::atan2(c2, d2);
    const double sy = c2 * std::sin(angle) + d2 * std::cos(angle);
    straight = std::abs(c2 * std::cos(angle) - d2 * std::sin(angle)) <= 1e-4 * std::max(1., std::hypot(c2, d2));
    const auto tidy = [](double v) { return std::abs(v - std::round(v)) < 1e-6 ? float(std::round(v)) : float(v); };
    uv.scale = {tidy(sx), tidy(sy)};
    uv.rotation = tidy(angle);
    uv.offset = {tidy(e2), tidy(f2)};
    return uv;
}

std::string unitName(double meters) {
    const std::pair<double, const char*> names[]{{1, "meter"}, {.01, "centimeter"}, {.001, "millimeter"}, {.1, "decimeter"}, {1000, "kilometer"},
                                                 {.0254, "inch"}, {.3048, "foot"}, {.9144, "yard"}, {1609.344, "mile"}};
    for (const auto& [size, name] : names)
        if (std::abs(meters / size - 1) < 1e-4) return name;
    auto text = std::to_string(meters);
    while (text.ends_with('0') || text.ends_with('.')) text.pop_back();
    return text + " meters";
}

std::vector<std::uint32_t> Materials::wear(const std::vector<const Draft*>& slots, const std::vector<std::string>& has, const std::string& mesh, int (&take)[2]) {
    const auto find = [&](const std::string& name) {
        const auto it = std::find(has.begin(), has.end(), name);
        return it == has.end() ? 0 : int(it - has.begin());
    };
    std::vector<int> read;  // Sets that some texture needs.
    for (const auto* draft : slots)
        for (const auto& bound : draft->asset.textures) {
            const auto set = draft->sets.find(bound.role);
            const int at = set == draft->sets.end() ? 0 : find(set->second);
            if (std::find(read.begin(), read.end(), at) == read.end()) read.push_back(at);
        }
    const int count = int(has.size());
    take[0] = count > 0 ? 0 : -1, take[1] = count > 1 ? 1 : -1;
    if (std::any_of(read.begin(), read.end(), [](int at) { return at > 1; })) take[0] = read[0], take[1] = read.size() > 1 ? read[1] : 0;
    if (count > 2) losses_.push_back({mesh, std::to_string(count) + " sets of texture coordinates; " + has[std::size_t(take[0])] + " and " + has[std::size_t(take[1])] + " are kept"});
    if (!read.empty() && !count) losses_.push_back({mesh, "wears textures but has no texture coordinates"});
    std::vector<std::uint32_t> out;
    for (const auto* draft : slots) {
        std::vector<int> sets;
        for (const auto& bound : draft->asset.textures) {
            const auto set = draft->sets.find(bound.role);
            const int at = set == draft->sets.end() ? 0 : find(set->second);
            sets.push_back(at == take[1] && at != take[0] ? 1 : at == take[0] ? 0 : -1);
        }
        const auto [it, added] = made_.emplace(std::pair{draft, sets}, std::uint32_t(model_.materials.size()));
        if (added) {
            auto material = draft->asset;
            material.key = draft->asset.name.empty() && draft->index == SIZE_MAX ? "defaultMaterial" : keys_.add("material", material.name, draft->index);
            for (std::size_t i = sets.size(); i-- > 0;) {
                const auto role = material.textures[i].role;
                if (sets[i] == 1) material.data.uv[*materialTexture(role)].set = 1;
                if (sets[i] >= 0) continue;
                losses_.push_back({material.key + "/" + role, "reads a third set of texture coordinates; two at a time can be used, and the texture is left out"});
                material.data.uv.erase(*materialTexture(role));
                material.textures.erase(material.textures.begin() + std::ptrdiff_t(i));
            }
            model_.materials.push_back(std::move(material));
        }
        out.push_back(it->second);
    }
    return out;
}
}
