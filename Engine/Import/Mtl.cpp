// Wavefront MTL with the common PBR additions, mapped onto the engine's metallic-roughness material.
#include "Text.hpp"
#include <haniya/assets/Wavefront.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace haniya::importers {
namespace {
struct Map {
    std::string file, where;
    render::TextureUv uv;
    bool clamp = false;
    float strength = 1;
};
struct Entry {
    std::string name, where;
    std::map<std::string, std::vector<float>, std::less<>> values;
    std::map<std::string, Map, std::less<>> maps;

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
    const Map* map(std::string_view key) const {
        const auto it = maps.find(key);
        return it == maps.end() ? nullptr : &it->second;
    }
};

Map parseMap(const Line& line) {
    const auto name = assets::mapNameAt(line.words);
    if (name == line.words.size()) fail(ErrorCode::Corrupt, line.where(), "texture map without a file");
    Map map;
    map.where = line.where();
    render::Vec2 scale{1, 1}, offset{};
    for (std::size_t i = 1; i < name; ++i) {
        const auto option = line.words[i];
        const bool pair = i + 2 < name && !(line.words[i + 2].starts_with('-') && line.words[i + 2].size() > 1 && std::isalpha(static_cast<unsigned char>(line.words[i + 2][1])));
        if (option == "-s") scale = {numberAt<float>(line, i + 1), pair ? numberAt<float>(line, i + 2) : 1};
        if (option == "-o") offset = {numberAt<float>(line, i + 1), pair ? numberAt<float>(line, i + 2) : 0};
        if (option == "-clamp") map.clamp = line.words[i + 1] == "on";
        if (option == "-bm") map.strength = numberAt<float>(line, i + 1);
    }
    map.file = assets::nameFrom(line.words, name);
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
            out.back().maps[op] = parseMap(line);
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
    const Source& source;
    const std::string path;
    const Settings& settings;
    std::vector<Loss>& losses;
    ModelAsset& model;
    std::map<std::string, std::uint32_t> images{};  // By file, usage and wrapping.
    double used = 0;

    ImageAsset read(const Map& map, Usage usage) {
        try {
            const auto file = take(assets::resolve(path, map.file));
            auto one = settings;
            one.usage = usage;
            one.limit.bytes -= std::min(one.limit.bytes, std::size_t(used));
            auto image = readEmbedded(source, file, take(source.file(file)), {}, one, losses);
            if (map.clamp) image.texture.wrap = render::Wrap::Clamp;
            used += double(image.texture.bytes());
            return image;
        } catch (const Error& e) {
            fail(e.code, path + " " + map.where, map.file + ": " + e.message);
        }
    }
    std::uint32_t keep(ImageAsset image) {
        model.images.push_back(std::move(image));
        return std::uint32_t(model.images.size() - 1);
    }
    void bind(MaterialAsset& out, std::string role, std::uint32_t image, std::string channels, const render::TextureUv& uv) {
        if (uv != render::TextureUv{}) out.data.uv[*materialTexture(role)] = uv;
        out.textures.push_back({std::move(role), image, model.images[image].usage, std::move(channels)});
    }
    std::uint32_t shared(const Map& map, Usage usage) {
        const auto key = map.file + (map.clamp ? "|clamp|" : "|") + std::string(usageName(usage));
        const auto it = images.find(key);
        return it != images.end() ? it->second : images[key] = keep(read(map, usage));
    }
    void lost(const Entry& e, std::string what) { losses.push_back({path + " " + e.where, e.name + ": " + std::move(what)}); }

    // Copies one channel of `from` into `to`. Both must be 8-bit and the same size.
    bool merge(const Entry& e, ImageAsset& to, const ImageAsset& from, int source_, int target, const char* what) {
        if (to.texture.width != from.texture.width || to.texture.height != from.texture.height ||
            to.texture.format != render::PixelFormat::RGBA8 || from.texture.format != render::PixelFormat::RGBA8) {
            lost(e, std::string(what) + " needs the same size and 8 bits as the map it is combined with");
            return false;
        }
        for (std::size_t i = 0; i < to.texture.pixels.size(); i += 4) to.texture.pixels[i + std::size_t(target)] = from.texture.pixels[i + std::size_t(source_)];
        return true;
    }

    void base(const Entry& e, MaterialAsset& out) {
        auto& m = out.data;
        const auto kd = e.color("kd").value_or(base::Vec3{1, 1, 1});
        m.baseColor = {kd.x, kd.y, kd.z, std::clamp(e.get("d", 1 - e.get("tr", 0)), 0.f, 1.f)};
        if (m.baseColor.a < 1) m.alpha = render::AlphaMode::Blend;
        const auto* color = e.map("map_kd");
        const auto* mask = e.map("map_d");
        if (!mask) {
            if (!color) return;
            const auto image = shared(*color, Usage::Color);
            bind(out, "baseColor", image, "rgba", color->uv);
            return;
        }
        auto alpha = read(*mask, Usage::Data);
        // Masks are grey pictures or live in the alpha channel of the colour map.
        const int channel = alpha.alpha ? 3 : 0;
        auto image = color ? read(*color, Usage::Color) : alpha;
        if (!color) {
            image.usage = Usage::Color;
            image.texture.srgb = render::supportsSrgb(image.texture);
            for (std::size_t i = 0; i < image.texture.pixels.size(); ++i)
                if (i % 4 != 3 && image.texture.format == render::PixelFormat::RGBA8) image.texture.pixels[i] = 255;
        }
        if (merge(e, image, alpha, channel, 3, "map_d")) {
            bool partial = false;
            image.alpha = false;
            for (std::size_t i = 3; i < image.texture.pixels.size(); i += 4) {
                image.alpha |= image.texture.pixels[i] != 255;
                partial |= image.texture.pixels[i] != 0 && image.texture.pixels[i] != 255;
            }
            if (image.alpha && m.alpha == render::AlphaMode::Opaque) m.alpha = partial ? render::AlphaMode::Blend : render::AlphaMode::Mask;
        }
        bind(out, "baseColor", keep(std::move(image)), "rgba", color ? color->uv : mask->uv);
    }

    void surface(const Entry& e, MaterialAsset& out) {
        auto& m = out.data;
        const auto* rough = e.map("map_pr");
        const auto* metal = e.map("map_pm");
        m.metallic = std::clamp(e.get("pm", metal ? 1.f : 0.f), 0.f, 1.f);
        m.roughness = e.values.contains("pr") ? std::clamp(e.get("pr", 1), 0.f, 1.f)
                    : rough ? 1.f : e.values.contains("ns") ? std::clamp(std::sqrt(2 / (std::max(0.f, e.get("ns", 0)) + 2)), 0.f, 1.f) : 1.f;
        if (rough || metal) {
            auto image = read(rough ? *rough : *metal, Usage::Data);
            // Grey in, green and blue out; a channel without a map is left at full.
            const auto grey = image;
            bool ok = image.texture.format == render::PixelFormat::RGBA8;
            if (!ok) lost(e, "roughness and metallic maps are read from 8-bit images");
            else {
                for (std::size_t i = 0; i < image.texture.pixels.size(); i += 4) image.texture.pixels[i + (rough ? 2 : 1)] = 255;
                if (!rough) ok = merge(e, image, grey, 0, 2, "map_Pm");
                else if (metal && !merge(e, image, read(*metal, Usage::Data), 0, 2, "map_Pm")) m.metallic = 0;
            }
            if (ok) bind(out, "metallicRoughness", keep(std::move(image)), "g:roughness b:metallic", rough ? rough->uv : metal->uv);
        }
        if (const auto ks = e.color("ks")) {
            // Exporters write a specular level of one half for ordinary surfaces.
            const auto raw = e.values.find("ks")->second;
            const float level = *std::max_element(raw.begin(), raw.end());
            const float most = std::max({ks->x, ks->y, ks->z});
            m.specular = std::clamp(level * 2, 0.f, 1.f);
            if (most > 0) m.specularColor = {ks->x / most, ks->y / most, ks->z / most};
        }
        if (const auto* map = e.map("map_ks")) bind(out, "specularColor", shared(*map, Usage::Color), "rgb", map->uv);
        if (e.get("ni", 0) > 1) m.ior = e.get("ni", 1.5f);
        m.clearcoat = std::clamp(e.get("pc", 0), 0.f, 1.f);
        m.clearcoatRoughness = std::clamp(e.get("pcr", 0), 0.f, 1.f);
        m.unlit = e.values.contains("illum") && e.get("illum", 2) == 0;
    }

    void details(const Entry& e, MaterialAsset& out) {
        const auto* glow = e.map("map_ke");
        auto ke = e.color("ke").value_or(base::Vec3{});
        if (glow && ke == base::Vec3{}) ke = {1, 1, 1};
        out.data.emissive = ke;
        if (glow) bind(out, "emissive", shared(*glow, Usage::Color), "rgb", glow->uv);
        const auto* normal = e.map("norm");
        if (const auto* bump = e.map("map_bump"); bump && !normal) {
            // Many exporters write a normal map here; those are coloured, heights are grey.
            const auto image = read(*bump, Usage::Normal);
            const auto& p = image.texture.pixels;
            bool grey = image.texture.format == render::PixelFormat::RGBA8;
            for (std::size_t i = 0; i < p.size() && grey; i += 4) grey = p[i] == p[i + 1] && p[i] == p[i + 2];
            if (grey) lost(e, "height map " + bump->file + " is not used; bake it to a normal map and name it with norm");
            else normal = bump;
        }
        if (normal) {
            bind(out, "normal", shared(*normal, Usage::Normal), "rgb", normal->uv);
            out.data.normalScale = normal->strength;
        }
        for (const char* key : {"map_ns", "disp", "map_disp", "decal", "map_ps", "refl", "map_refl"})
            if (e.map(key)) lost(e, std::string(key) + " is not used");
        for (const char* key : {"ps", "aniso"})
            if (e.get(key, 0) != 0) lost(e, std::string(key) + " is not used");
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
    Library library{source, file, settings, losses, model};
    for (const auto& image : model.images) library.used += double(image.texture.bytes());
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
