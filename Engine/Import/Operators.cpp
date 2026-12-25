// asset.texture, asset.model, asset.sound, asset.font and asset.data: files as content nodes, cached and combined
// like generated ones.
#include "Readers.hpp"
#include <algorithm>
#include <haniya/content/Geometry.hpp>
#include <haniya/render/Names.hpp>

namespace haniya::importers {
namespace {
using assets::Kind;

Status pack(ImageAsset& image, const content::Request& r) {
    const auto as = r.option("compress");
    if (as == "none") return {};
    auto packed = compress(image, as, *r.losses);
    if (const auto* error = std::get_if<Error>(&packed))
        return Error{error->code, std::string(r.option("path")) + (error->path.empty() ? "" : "#" + error->path), error->message};
    image = std::get<ImageAsset>(std::move(packed));
    return {};
}

// Stretched highlights follow the tangents of a mesh, which many files leave to be worked out from its texture coordinates.
Status directions(ModelAsset& model) {
    for (auto& mesh : model.meshes) {
        auto& d = mesh.data;
        if (!d.tangents.empty() || d.uvs.empty() || !d.layout.empty() || d.topology != render::Topology::Triangles) continue;
        if (std::none_of(mesh.materials.begin(), mesh.materials.end(), [&](std::uint32_t i) { return model.materials.at(i).data.anisotropy > 0; })) continue;
        if (auto error = content::computeTangents(d)) return error;
    }
    return {};
}

void addCompression(content::Operator& op, const char* standard) {
    op.stringDefaults["compress"] = standard;
    op.paramMeta["compress"].choices = {"none", "auto", "bc7", "bc1", "bc3", "bc4", "bc5", "bc6h"};
    op.paramMeta["compress"].description = "Block compression: a quarter of the memory or less, and faster to draw. \"auto\" takes bc7 for colours, bc5 for normal maps, bc4 for one channel and bc6h for HDR.";
}

content::Operator reader(std::shared_ptr<const assets::Importers> table, Kind kind) {
    content::Operator op;
    op.version = kind == Kind::Model ? 3 : 1;
    op.category = "asset";
    op.outputKind = kind == Kind::Image ? "image" : kind == Kind::Model ? "model" : kind == Kind::Sound ? "sound" : "font";
    op.stringDefaults["path"] = "";
    op.file = "path";
    op.paramMeta["path"].description = "Project file. Its content decides the format, not its extension.";
    op.defaults["strict"] = 0;
    op.paramMeta["strict"].boolean = true;
    op.paramMeta["strict"].description = "Fail instead of leaving out what the engine cannot represent.";
    if (kind == Kind::Image || kind == Kind::Model) addCompression(op, "none");
    op.references = [table](std::string_view path, std::string_view bytes) { return references(*table, path, bytes); };
    op.evaluate = [table = std::move(table), kind](const content::Request& r) -> Result<Value> {
        Settings settings;
        settings.strict = r.params.at("strict") != 0;
        settings.limit = r.limit;
        if (kind == Kind::Image) {
            const auto usage = r.option("usage");
            settings.size = float(r.params.at("size"));
            settings.layer = r.option("layer");
            const auto frames = r.option("frames");
            settings.frames = frames == "sheet" ? Frames::Sheet : frames == "array" ? Frames::Array : Frames::First;
            settings.usage = usage == "data" ? Usage::Data : usage == "normal" ? Usage::Normal : Usage::Color;
        } else if (kind == Kind::Model) {
            settings.scale = float(r.params.at("scale"));
            settings.origin = r.option("origin");
            settings.lights = r.params.at("lights") != 0;
            settings.cameras = r.params.at("cameras") != 0;
            settings.lightScale = float(r.params.at("lightScale"));
            settings.skipMissing = r.option("missing") == "skip";
        } else if (kind == Kind::Font) {
            settings.face = std::uint32_t(r.params.at("face"));
        } else if (const auto track = r.params.at("track"); track >= 0) {
            settings.track = std::uint32_t(track);
        }
        const auto path = r.option("path");
        auto bytes = (*r.viewFileFn)(path);
        if (auto* error = std::get_if<Error>(&bytes)) return *error;
        auto loaded = load(*table, {path, std::get<std::string_view>(bytes), *r.viewFileFn, table.get()}, kind, settings, *r.losses);
        auto* value = std::get_if<Value>(&loaded);
        if (auto* model = value ? std::get_if<ModelAsset>(value) : nullptr) {
            for (auto& each : model->images)
                if (auto error = pack(each, r)) return *error;
            if (auto error = directions(*model)) return *error;
        }
        auto* image = value ? std::get_if<ImageAsset>(value) : nullptr;
        if (!image) return loaded;
        const auto wrap = r.option("wrap");
        image->texture.wrap = wrap == "clamp" ? render::Wrap::Clamp : wrap == "mirror" ? render::Wrap::Mirror : render::Wrap::Repeat;
        image->texture.filter = render::traits(image->texture.format).integer() ? render::Filter::Nearest : *render::named<render::Filter>(r.option("filter"));
        if (r.params.at("mipmaps") == 0) {
            image->texture.mipmaps = false;
            image->texture.mipPixels.clear();
        }
        if (auto error = pack(*image, r)) return *error;
        return loaded;
    };
    return op;
}
}

Status addOperators(content::Registry& registry, std::shared_ptr<const assets::Importers> table) {
    content::Operator packed;
    packed.version = 1;
    packed.inputs = 1;
    packed.inputKinds = {"image"};
    packed.outputKind = "image";
    packed.category = "texture";
    addCompression(packed, "auto");
    packed.summary = "Block compression for images that code makes, with all smaller levels. Files have the option \"compress\".";
    packed.example = "gen.compress(gen.checker({ width: 256, height: 256 }), { compress: \"bc1\" })";
    packed.evaluate = [](const content::Request& r) -> Result<Value> {
        auto image = std::get<ImageAsset>(*r.inputs[0]);
        if (auto error = pack(image, r)) return Error{error->code, "compress", error->message};
        return Value{std::move(image)};
    };
    if (auto error = registry.add("compress", std::move(packed))) return error;

    auto texture = reader(table, Kind::Image);
    texture.summary = "An image file as a texture. 16-bit and HDR files keep their precision.";
    texture.example = "asset.texture(\"Art/brick.jpg\")";
    texture.stringDefaults.insert({{"usage", "color"}, {"wrap", "repeat"}, {"filter", "linear"}, {"frames", "first"}, {"layer", ""}});
    texture.paramMeta["usage"].choices = {"color", "data", "normal"};
    texture.paramMeta["wrap"].choices = {"repeat", "clamp", "mirror"};
    texture.paramMeta["filter"].choices = {"linear", "nearest", "crisp"};
    texture.paramMeta["frames"].choices = {"first", "sheet", "array"};
    texture.paramMeta["frames"].description = "What becomes of an animated image: its first frame, all frames in rows from the top left, or a texture array.";
    texture.paramMeta["layer"].description = "Which picture of an OpenEXR file with several layers or parts; without it the first.";
    texture.defaults["size"] = 0;
    texture.paramMeta["size"].min = 0;
    texture.paramMeta["size"].description = "Pixels along the longer side of a drawing (SVG); 0 is the size it asks for.";
    texture.defaults["mipmaps"] = 1;
    texture.paramMeta["mipmaps"].boolean = true;
    if (auto error = registry.add("asset.texture", std::move(texture))) return error;

    auto model = reader(table, Kind::Model);
    model.summary = "A model file with its hierarchy, materials and images.";
    model.example = "asset.model(\"Models/fox.glb\", { origin: \"bottom\" })";
    model.defaults["scale"] = 1;
    model.stringDefaults["origin"] = "source";
    model.paramMeta["origin"].choices = {"source", "center", "bottom"};
    for (const char* part : {"lights", "cameras"}) {
        model.defaults[part] = 0;
        model.paramMeta[part].boolean = true;
    }
    model.paramMeta["lights"].description = "Lights in the file become lights of its nodes.";
    model.paramMeta["cameras"].description = "Cameras in the file become cameras of its nodes, which draw as soon as the model is in the world.";
    model.defaults["lightScale"] = 1;
    model.paramMeta["lightScale"].min = 0;
    model.paramMeta["lightScale"].description = "Times the intensity of the lights in the file.";
    model.stringDefaults["missing"] = "error";
    model.paramMeta["missing"].choices = {"error", "skip"};
    model.paramMeta["missing"].description = "Pictures the file names that are not in the project: an error, or left out.";
    if (auto error = registry.add("asset.model", std::move(model))) return error;

    auto sound = reader(table, Kind::Sound);
    sound.summary = "A sound or music file for ctx.playSound.";
    sound.example = "asset.sound(\"Music/theme.ogg\")";
    sound.defaults["track"] = -1;
    sound.paramMeta["track"].integer = true;
    sound.paramMeta["track"].min = -1;
    sound.paramMeta["track"].description = "Which sound of an Ogg file with several that play at the same time, counted from 0; -1 is the first, and says so.";
    if (auto error = registry.add("asset.sound", std::move(sound))) return error;

    auto font = reader(table, Kind::Font);
    font.summary = "A font file, or one font of a collection, for text by its key.";
    font.example = "asset.font(\"Fonts/title.ttf\", { key: \"title\" })";
    font.defaults["face"] = 0;
    font.paramMeta["face"].integer = true;
    font.paramMeta["face"].min = 0;
    if (auto error = registry.add("asset.font", std::move(font))) return error;

    content::Operator data;
    data.version = 1;
    data.category = "asset";
    data.outputKind = "data";
    data.stringDefaults["path"] = "";
    data.file = "path";
    data.paramMeta["path"].description = "Project file, in whatever format.";
    data.summary = "The bytes of a file as they are, for ctx.readData, ctx.readText and what packages make of them.";
    data.example = "asset.data(\"Data/words.csv\")";
    data.evaluate = [](const content::Request& r) -> Result<Value> {
        const std::string path(r.option("path"));
        auto bytes = (*r.viewFileFn)(path);
        if (auto* error = std::get_if<Error>(&bytes)) return *error;
        const auto view = std::get<std::string_view>(bytes);
        return Value{content::DataAsset{{view.begin(), view.end()}, assets::extension(path)}};
    };
    return registry.add("asset.data", std::move(data));
}
}
