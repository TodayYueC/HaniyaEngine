// Wavefront MTL with the common PBR additions, mapped onto the engine's metallic-roughness material.
#include "Surface.hpp"
#include "Text.hpp"
#include <haniya/assets/Wavefront.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>

namespace haniya::importers {
namespace {
struct Picture : Map {
    float strength = 1;
};
struct Entry {
    std::string name, where;
    std::map<std::string, std::vector<float>, std::less<>> values;
    std::map<std::string, Picture, std::less<>> maps;

    float get(std::string_view key, float fallback) const {
        const auto it = values.find(key);
        return it == values.end() ? fallback : it->second[0];
    }
    std::optional<base::Vec3> color(std::string_view key) const {
        const auto it = values.find(key);
        if (it == values.end()) return {};
        const auto& v = it->second;
        const auto channel = [&](std::size_t i) { return linearChannel(std::max(0.f, v[v.size() < 3 ? 0 : i])); };
        return base::Vec3{channel(0), channel(1), channel(2)};
    }
    const Picture* map(std::string_view key) const {
        const auto it = maps.find(key);
        return it == maps.end() ? nullptr : &it->second;
    }
};

Picture parseMap(const Line& line, const std::string& path) {
    const auto name = assets::mapNameAt(line.words);
    if (name == line.words.size()) fail(ErrorCode::Corrupt, line.where(), "texture map without a file");
    Picture map;
    map.where = path + " " + line.where();
    render::Vec2 scale{1, 1}, offset{};
    for (std::size_t i = 1; i < name; ++i) {
        const auto option = line.words[i];
        const bool pair = i + 2 < name && !(line.words[i + 2].starts_with('-') && line.words[i + 2].size() > 1 && std::isalpha(static_cast<unsigned char>(line.words[i + 2][1])));
        if (option == "-s") scale = {numberAt<float>(line, i + 1), pair ? numberAt<float>(line, i + 2) : 1};
        if (option == "-o") offset = {numberAt<float>(line, i + 1), pair ? numberAt<float>(line, i + 2) : 0};
        if (option == "-clamp" && line.words[i + 1] == "on") map.wrap = map.wrapV = render::Wrap::Clamp;
        if (option == "-bm") map.strength = numberAt<float>(line, i + 1);
    }
    map.file = assets::nameFrom(line.words, name);
    auto place = assets::resolve(path, map.file);
    if (auto* inside = std::get_if<std::string>(&place)) map.places = {std::move(*inside)};
    // Rows run upwards in MTL and downwards here.
    map.uv.scale = scale;
    map.uv.offset = {offset.x, 1 - scale.y - offset.y};
    return map;
}

std::vector<Entry> parse(std::string_view text, std::vector<Loss>& losses, const std::string& path) {
    static const std::map<std::string_view, std::string_view> alias{{"bump", "map_bump"}, {"map_norm", "norm"}, {"map_kn", "norm"}};
    static const std::set<std::string_view> maps{"map_ka", "map_kd", "map_ks", "map_ke", "map_ns", "map_d", "map_bump", "norm", "disp",
                                                 "map_disp", "decal", "map_pr", "map_pm", "map_ps", "refl", "map_refl"};
    static const std::set<std::string_view> numbers{"ka", "kd", "ks", "ke", "ns", "ni", "d", "tr", "tf", "illum", "pr", "pm", "ps", "pc", "pcr",
                                                    "aniso", "anisor", "sharpness"};
    std::vector<Entry> out;
    eachLine(text, [&](const Line& line) {
        std::string op(line.words[0]);
        for (auto& c : op) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (const auto it = alias.find(op); it != alias.end()) op = it->second;
        if (op == "newmtl") {
            out.push_back({std::string(line.rest()), line.where(), {}, {}});
            return;
        }
        if (out.empty()) fail(ErrorCode::Corrupt, line.where(), "'" + op + "' before the first newmtl");
        if (maps.contains(op)) {
            out.back().maps[op] = parseMap(line, path);
        } else if (numbers.contains(op)) {
            std::vector<float> values;
            std::size_t from = 1;
            if (line.words.size() > 1 && line.words[1] == "-halo") ++from;
            if (line.words.size() > 1 && (line.words[1] == "spectral" || line.words[1] == "xyz")) {
                losses.push_back({path + " " + line.where(), "spectral and CIE colours are not used"});
                return;
            }
            for (std::size_t i = from; i < line.words.size(); ++i) values.push_back(numberAt<float>(line, i));
            if (values.empty()) (void)numberAt<float>(line, from);
            out.back().values[op] = std::move(values);
        }
    });
    return out;
}

struct Library {
    const std::string path;
    std::vector<Loss>& losses;
    Surface maps;

    const Picture* picture(const Entry& e, std::string_view key) {
        const auto* found = e.map(key);
        return found && maps.has(*found) ? found : nullptr;
    }
    void lost(const Entry& e, std::string what) { losses.push_back({path + " " + e.where, e.name + ": " + std::move(what)}); }

    void base(const Entry& e, MaterialAsset& out) {
        auto& m = out.data;
        const auto kd = e.color("kd").value_or(base::Vec3{1, 1, 1});
        m.baseColor = {kd.x, kd.y, kd.z, std::clamp(e.get("d", 1 - e.get("tr", 0)), 0.f, 1.f)};
        if (m.baseColor.a < 1) m.alpha = render::AlphaMode::Blend;
        maps.base(out, picture(e, "map_kd"), picture(e, "map_d"), Mask::Opacity);
    }

    void surface(const Entry& e, MaterialAsset& out) {
        auto& m = out.data;
        const auto* rough = picture(e, "map_pr");
        const auto* metal = picture(e, "map_pm");
        m.metallic = std::clamp(e.get("pm", metal ? 1.f : 0.f), 0.f, 1.f);
        m.roughness = e.values.contains("pr") ? std::clamp(e.get("pr", 1), 0.f, 1.f)
                    : rough ? 1.f : e.values.contains("ns") ? std::clamp(std::sqrt(2 / (std::max(0.f, e.get("ns", 0)) + 2)), 0.f, 1.f) : 1.f;
        maps.roughness(out, rough, metal, false);
        if (const auto ks = e.color("ks")) {
            // Exporters write a specular level of one half for ordinary surfaces.
            const auto raw = e.values.find("ks")->second;
            const float level = *std::max_element(raw.begin(), raw.end());
            const float most = std::max({ks->x, ks->y, ks->z});
            m.specular = std::clamp(level * 2, 0.f, 1.f);
            if (most > 0) m.specularColor = {ks->x / most, ks->y / most, ks->z / most};
        }
        if (const auto* map = picture(e, "map_ks")) maps.bind(out, "specularColor", *map, Usage::Color, "rgb");
        if (e.get("ni", 0) > 1) m.ior = e.get("ni", 1.5f);
        m.clearcoat = std::clamp(e.get("pc", 0), 0.f, 1.f);
        m.clearcoatRoughness = std::clamp(e.get("pcr", 0), 0.f, 1.f);
        if (const float sheen = std::clamp(e.get("ps", 0), 0.f, 1.f); sheen > 0) m.sheenColor = {sheen, sheen, sheen};
        m.anisotropy = std::clamp(e.get("aniso", 0), 0.f, 1.f);
        m.anisotropyRotation = e.get("anisor", 0) * 2 * std::numbers::pi_v<float>;
        m.unlit = e.values.contains("illum") && e.get("illum", 2) == 0;
    }

    void details(const Entry& e, MaterialAsset& out) {
        const auto* glow = picture(e, "map_ke");
        auto ke = e.color("ke").value_or(base::Vec3{});
        if (glow && ke == base::Vec3{}) ke = {1, 1, 1};
        out.data.emissive = ke;
        if (glow) maps.bind(out, "emissive", *glow, Usage::Color, "rgb");
        if (const auto* normal = picture(e, "norm")) maps.normal(out, *normal, normal->strength);
        else if (const auto* bump = picture(e, "map_bump")) maps.bump(out, *bump, bump->strength);
        for (const char* key : {"map_ns", "disp", "map_disp", "decal", "map_ps", "refl", "map_refl"})
            if (e.map(key)) lost(e, std::string(key) + " is not used");
    }
};
}

void readMtl(const Source& source, std::string_view path, std::string_view text, const Settings& settings, std::vector<Loss>& losses,
             ModelAsset& model, std::map<std::string, std::uint32_t>& names) {
    const std::string file(path);
    std::vector<Entry> entries;
    try {
        entries = parse(text, losses, file);
    } catch (const Error& e) {
        fail(e.code, {}, e.path + ": " + e.message);
    }
    Library library{file, losses, Surface(source, settings, losses, model)};
    for (const auto& entry : entries) {
        if (names.contains(entry.name)) continue;  // The first definition counts.
        MaterialAsset out;
        out.name = entry.name;
        out.key = "material/" + entry.name;
        library.base(entry, out);
        library.surface(entry, out);
        library.details(entry, out);
        names.emplace(entry.name, std::uint32_t(model.materials.size()));
        model.materials.push_back(std::move(out));
    }
}
}
