// asset.texture, asset.model, asset.sound and asset.font: files as content nodes, cached and combined
// like generated ones.
#include "Readers.hpp"

namespace haniya::importers {
namespace {
using assets::Kind;

content::Operator reader(std::shared_ptr<const assets::Importers> table, Kind kind) {
    content::Operator op;
    op.version = 1;
    op.category = "asset";
    op.outputKind = kind == Kind::Image ? "image" : kind == Kind::Model ? "model" : kind == Kind::Sound ? "sound" : "font";
    op.stringDefaults["path"] = "";
    op.file = "path";
    op.paramMeta["path"].description = "Project file. Its content decides the format, not its extension.";
    op.defaults["strict"] = 0;
    op.paramMeta["strict"].boolean = true;
    op.paramMeta["strict"].description = "Fail instead of leaving out what the engine cannot represent.";
    op.references = [table](std::string_view path, std::string_view bytes) { return references(*table, path, bytes); };
    op.evaluate = [table = std::move(table), kind](const content::Request& r) -> Result<Value> {
        Settings settings;
        settings.strict = r.params.at("strict") != 0;
        settings.limit = r.limit;
        if (kind == Kind::Image) {
            const auto usage = r.option("usage");
            settings.usage = usage == "data" ? Usage::Data : usage == "normal" ? Usage::Normal : Usage::Color;
        } else if (kind == Kind::Model) {
            settings.scale = float(r.params.at("scale"));
            settings.origin = r.option("origin");
        } else if (kind == Kind::Font) {
            settings.face = std::uint32_t(r.params.at("face"));
        }
        const auto path = r.option("path");
        auto bytes = (*r.viewFileFn)(path);
        if (auto* error = std::get_if<Error>(&bytes)) return *error;
        auto loaded = load(*table, {path, std::get<std::string_view>(bytes), *r.viewFileFn, table.get()}, kind, settings, *r.losses);
        auto* value = std::get_if<Value>(&loaded);
        auto* image = value ? std::get_if<ImageAsset>(value) : nullptr;
        if (!image) return loaded;
        const auto wrap = r.option("wrap");
        image->texture.wrap = wrap == "clamp" ? render::Wrap::Clamp : wrap == "mirror" ? render::Wrap::Mirror : render::Wrap::Repeat;
        image->texture.filter = r.option("filter") == "nearest" ? render::Filter::Nearest : render::Filter::Linear;
        if (r.params.at("mipmaps") == 0) image->texture.mipmaps = false;
        return loaded;
    };
    return op;
}
}

Status addOperators(content::Registry& registry, std::shared_ptr<const assets::Importers> table) {
    auto texture = reader(table, Kind::Image);
    texture.summary = "An image file as a texture. 16-bit and HDR files keep their precision.";
    texture.example = "asset.texture(\"Art/brick.jpg\")";
    texture.stringDefaults.insert({{"usage", "color"}, {"wrap", "repeat"}, {"filter", "linear"}});
    texture.paramMeta["usage"].choices = {"color", "data", "normal"};
    texture.paramMeta["wrap"].choices = {"repeat", "clamp", "mirror"};
    texture.paramMeta["filter"].choices = {"linear", "nearest"};
    texture.defaults["mipmaps"] = 1;
    texture.paramMeta["mipmaps"].boolean = true;
    if (auto error = registry.add("asset.texture", std::move(texture))) return error;

    auto model = reader(table, Kind::Model);
    model.summary = "A model file with its hierarchy, materials and images.";
    model.example = "asset.model(\"Models/fox.glb\", { origin: \"bottom\" })";
    model.defaults["scale"] = 1;
    model.stringDefaults["origin"] = "source";
    model.paramMeta["origin"].choices = {"source", "center", "bottom"};
    if (auto error = registry.add("asset.model", std::move(model))) return error;

    auto sound = reader(table, Kind::Sound);
    sound.summary = "A sound or music file for ctx.playSound.";
    sound.example = "asset.sound(\"Music/theme.ogg\")";
    if (auto error = registry.add("asset.sound", std::move(sound))) return error;

    auto font = reader(table, Kind::Font);
    font.summary = "A font file, or one font of a collection, for text by its key.";
    font.example = "asset.font(\"Fonts/title.ttf\", { key: \"title\" })";
    font.defaults["face"] = 0;
    font.paramMeta["face"].integer = true;
    font.paramMeta["face"].min = 0;
    return registry.add("asset.font", std::move(font));
}
}
