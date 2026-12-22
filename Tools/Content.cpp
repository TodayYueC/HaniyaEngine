// Device-free inspection of normalized source assets, including sidecar settings.
#include <haniya/import/Import.hpp>
#include <haniya/base/Digest.hpp>
#include <haniya/assets/Meta.hpp>
#include <nlohmann/json.hpp>
#include <charconv>
#include <iostream>

namespace {
using namespace haniya;
using Json = nlohmann::json;

template<class T> T take(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) throw *error;
    return std::get<T>(std::move(result));
}

Json point(base::Vec3 v) { return {v.x, v.y, v.z}; }

Json describe(const content::ImageAsset& a) {
    return {{"format",a.sourceFormat},{"channels",a.sourceChannels},{"bitDepth",a.bitDepth},{"alpha",a.alpha},
            {"size",{a.texture.width,a.texture.height}},{"usage",content::usageName(a.usage)},{"srgb",a.texture.srgb}};
}

Json uvOf(const render::MaterialData& m, const std::string& role) {
    const auto it = m.uv.find(*content::materialTexture(role));
    if (it == m.uv.end()) return 0;
    const auto& uv = it->second;
    return {{"set",uv.set},{"offset",{uv.offset.x,uv.offset.y}},{"scale",{uv.scale.x,uv.scale.y}},{"rotation",uv.rotation}};
}

Json describe(const content::ModelAsset& model) {
    const auto& f = model.facts;
    Json report{{"units",f.units},{"up",f.up},{"front",f.front},{"axisConversion",f.axisConversion},
                {"scale",f.scale},{"origin",f.origin},{"offset",point(f.offset)},
                {"bounds",{point(f.bounds.low),point(f.bounds.high)}}};
    for (auto field : {"nodes","meshes","materials","images"}) report[field] = Json::array();
    for (const auto& node : model.nodes) {
        const auto& a = node.local;
        report["nodes"].push_back({{"key",node.key},{"parent",node.parent},{"meshes",node.meshes},
            {"local",{point(a.axis[0]),point(a.axis[1]),point(a.axis[2]),point(a.origin)}},{"mirrored",node.mirrored}});
    }
    for (const auto& part : model.meshes)
        report["meshes"].push_back({{"key",part.key},{"vertices",part.data.positions.size()},
            {"triangles",part.data.indices.size()/3},{"materials",part.materials}});
    for (const auto& m : model.materials) {
        Json slots = Json::array();
        for (const auto& slot : m.textures)
            slots.push_back({{"image",slot.image},{"role",slot.role},{"channels",slot.channels},{"uv",uvOf(m.data,slot.role)},
                             {"usage",content::usageName(slot.usage)}});
        report["materials"].push_back({{"key",m.key},{"textures",slots}});
    }
    for (const auto& image : model.images) report["images"].push_back(describe(image));
    return report;
}

importers::Settings settings(const std::map<std::string,std::string>& values) {
    importers::Settings out;
    for (const auto& [key, v] : values) {
        auto fail = [&] { throw base::Error{base::ErrorCode::InvalidValue, key, "bad setting: " + v}; };
        if (key == "scale") {
            auto [end, ec] = std::from_chars(v.data(), v.data()+v.size(), out.scale);
            if (ec != std::errc() || end != v.data()+v.size() || !std::isfinite(out.scale) || out.scale <= 0) fail();
        } else if (key == "origin") {
            if (v != "source" && v != "center" && v != "bottom") fail();
            out.origin = v;
        } else if (key == "face" || key == "memory") {
            std::uint32_t number = 0;
            auto [end, ec] = std::from_chars(v.data(), v.data()+v.size(), number);
            if (ec != std::errc() || end != v.data()+v.size() || (key == "memory" && !number)) fail();
            if (key == "face") out.face = number;
            else out.limit = {std::size_t(number) << 20, "memory (MiB)"};
        } else if (key == "usage") {
            if (v == "normal") out.usage = content::Usage::Normal;
            else if (v == "data") out.usage = content::Usage::Data;
            else if (v != "color") fail();
        } else if (key == "strict") {
            if (v != "true" && v != "false") fail();
            out.strict = v == "true";
        }
    }
    return out;
}
}

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--formats") {
        Json formats = Json::object();
        const auto table = importers::standard();
        for (const auto& importer : table.all())
            if (dynamic_cast<const importers::Decoder*>(importer.get()))
                formats[std::string(assets::kindName(importer->kind()))][std::string(importer->name())] = importer->extensions();
        std::cout << Json{{"ok",true},{"result",{{"formats",formats}}}}.dump() << '\n';
        return 0;
    }
    if (argc < 3) throw base::Error{base::ErrorCode::InvalidValue, "args",
        "contentc ROOT FILE [scale=... origin=... usage=... face=... memory=MiB strict=true] | contentc --formats"};
    const std::string_view rootName = argv[1];
    const std::string path = argv[2], meta = assets::metaPath(path);
    std::map<std::string,std::string> values, given;
    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto pos = arg.find('=');
        const auto key = arg.substr(0,pos);
        if (pos == arg.npos || (key != "scale" && key != "origin" && key != "usage" && key != "strict" && key != "face" && key != "memory"))
            throw base::Error{base::ErrorCode::InvalidValue, "args", "unknown option " + arg};
        given[key] = arg.substr(pos+1);
    }
    auto root = take(assets::SourceRoot::open(std::u8string(rootName.begin(), rootName.end()), settings(given).limit.bytes));
    content::Collector output;
    if (root.exists(meta)) {
        values = take(assets::decodeMeta(take(root.read(meta)), meta)).settings;
        output.dependency(meta);
    }
    for (auto& [key, value] : given) values[key] = value;
    if (auto error = importers::importFile(root, path, settings(values), output)) throw *error;
    Json result{{"key",path},{"dependencies",output.dependencies},{"losses",Json::array()}};
    for (const auto& loss : output.losses) result["losses"].push_back({{"where",loss.where},{"what",loss.what}});
    if (output.models.contains(path)) {
        result["model"] = describe(output.models.at(path));
        result["digest"] = base::hex(content::digest(output.models.at(path)));
    }
    if (output.images.contains(path)) {
        result["image"] = describe(output.images.at(path));
        result["digest"] = base::hex(content::digest(output.images.at(path)));
    }
    if (output.sounds.contains(path)) {
        const auto& a = output.sounds.at(path);
        result["digest"] = base::hex(content::digest(a));
        result["sound"] = {{"format",a.sourceFormat},{"channels",a.channels},{"sampleRate",a.sampleRate},
                           {"frames",a.frames},{"seconds",a.seconds}};
        if (a.loop) result["sound"]["loop"] = *a.loop;
    }
    if (output.fonts.contains(path)) {
        const auto& a = output.fonts.at(path);
        result["digest"] = base::hex(content::digest(a));
        result["font"] = {{"format",a.sourceFormat},{"face",a.face},{"faces",a.faces},{"family",a.family}};
    }
    std::cout << Json{{"ok",true},{"result",result}}.dump() << '\n';
    return 0;
} catch (const base::Error& e) {
    Json error;
    base::writeError(e, [&](auto name, auto value) { error[name] = value; });
    std::cout << Json{{"ok",false},{"error",error}}.dump(-1,' ',false,Json::error_handler_t::replace) << '\n';
    return 1;
}
