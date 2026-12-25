#include "Readers.hpp"
#include <cmath>
#include <map>

namespace haniya::importers {
namespace {
using assets::Kind;
using Decode = std::function<Value(const Source&, const assets::Scan&, const Settings&, std::vector<Loss>&)>;

// A table entry of haniya_assets with its decoder.
class Format final : public Decoder {
public:
    Format(std::unique_ptr<assets::Importer> base, Decode decode) : base_(std::move(base)), decode_(std::move(decode)) {}
    std::string_view name() const noexcept override { return base_->name(); }
    std::uint32_t version() const noexcept override { return base_->version(); }
    Kind kind() const noexcept override { return base_->kind(); }
    std::vector<std::string_view> extensions() const override { return base_->extensions(); }
    std::uint64_t head() const noexcept override { return base_->head(); }
    bool matches(std::string_view bytes) const override { return base_->matches(bytes); }
    Result<assets::Scan> scan(std::string_view bytes) const override { return base_->scan(bytes); }
    Result<Value> decode(const Source& source, const Settings& settings, std::vector<Loss>& losses) const override try {
        const auto scan = take(base_->scan(source.bytes));
        return decode_(source, scan, settings, losses);
    } catch (const Error& error) {
        return error;
    }

private:
    std::unique_ptr<assets::Importer> base_;
    Decode decode_;
};

Kind kindOf(const Value& value) {
    if (std::holds_alternative<ImageAsset>(value)) return Kind::Image;
    if (std::holds_alternative<SoundAsset>(value)) return Kind::Sound;
    if (std::holds_alternative<FontAsset>(value)) return Kind::Font;
    return Kind::Model;
}

std::string at(std::string_view path, const std::string& where) {
    return where.empty() ? std::string(path) : std::string(path) + "#" + where;
}

std::string named(Kind kind) {
    const std::string name(assets::kindName(kind));
    return (name == "image" ? "an " : "a ") + name;
}

std::string formats(const assets::Importers& table, std::optional<Kind> kind = {}) {
    std::string out;
    for (const auto& importer : table.all())
        if ((!kind || importer->kind() == *kind) && dynamic_cast<const Decoder*>(importer.get()))
            for (const auto ext : importer->extensions()) out += (out.empty() ? "" : " ") + std::string(ext);
    return out;
}

// A file must be what its name says; a name with no known extension says nothing.
Status misnamed(const assets::Importers& table, std::string_view path, const assets::Importer& is) {
    const auto* named = table.find(path);
    if (!named || named == &is) return {};
    return Error{ErrorCode::InvalidValue, std::string(path), "the content is " + std::string(is.name()) + ", but the name ends in " + assets::extension(path) +
                 "; rename the file to " + std::string(is.extensions().front())};
}

// Reads files of a root on demand and keeps them for the source that asked.
class RootFiles {
public:
    RootFiles(assets::SourceRoot& root, const assets::Importers& table) : root_(root), table_(table) {}
    Result<std::string_view> read(std::string_view path) {
        const std::string name(path);
        auto it = files_.find(name);
        if (it == files_.end()) {
            auto bytes = root_.read(name);
            if (auto* error = std::get_if<Error>(&bytes)) return *error;
            it = files_.emplace(name, std::get<std::string>(std::move(bytes))).first;
        }
        return std::string_view(it->second);
    }
    Result<Source> open(std::string_view path) {
        auto bytes = read(path);
        if (auto* error = std::get_if<Error>(&bytes)) return *error;
        return Source{path, std::get<std::string_view>(bytes), [this](std::string_view other) { return read(other); }, &table_};
    }
    const std::map<std::string, std::string>& files() const { return files_; }

private:
    assets::SourceRoot& root_;
    const assets::Importers& table_;
    std::map<std::string, std::string> files_;
};
}

assets::Importers standard() {
    std::map<std::string_view, Decode> decoders;
    for (const char* name : {"png", "jpeg", "bmp", "gif", "hdr", "tga"})
        decoders[name] = [name](const Source& s, const auto&, const Settings& o, auto& losses) { return readImage(s.bytes, name, o, losses); };
    const auto only = [](const Settings& o) { if (o.track.value_or(0)) fail(ErrorCode::OutOfRange, "track", "track " + std::to_string(*o.track) + " of a file with one sound; only Ogg files hold several"); };
    decoders["wav"] = [only](const Source& s, const auto&, const Settings& o, auto&) { return only(o), readWave(s.bytes, o); };
    decoders["mp3"] = [only](const Source& s, const auto&, const Settings& o, auto&) { return only(o), readMp3(s.bytes, o); };
    decoders["flac"] = [only](const Source& s, const auto&, const Settings& o, auto&) { return only(o), readFlac(s.bytes, o); };
    decoders["ogg"] = [](const Source& s, const auto&, const Settings& o, auto& losses) { return readOgg(s.bytes, o, losses); };
    decoders["font"] = [](const Source& s, const auto&, const Settings& o, auto&) { return readFont(s.bytes, o); };
    decoders["gltf"] = [](const Source& s, const auto& scan, const Settings& o, auto& losses) { return readGltf(s, false, scan, o, losses); };
    decoders["glb"] = [](const Source& s, const auto& scan, const Settings& o, auto& losses) { return readGltf(s, true, scan, o, losses); };
    decoders["obj"] = [](const Source& s, const auto&, const Settings& o, auto& losses) { return readObj(s, o, losses); };
    assets::Importers out;
    for (auto& importer : assets::Importers::standard().take()) {
        if (const auto found = decoders.find(importer->name()); found != decoders.end())
            importer = std::make_unique<Format>(std::move(importer), std::move(found->second));
        (void)out.add(std::move(importer));
    }
    addModules(out);
    return out;
}

Result<Value> load(const assets::Importers& table, const Source& source, Kind kind, const Settings& settings, std::vector<Loss>& losses) {
    const std::string path(source.path);
    const auto* importer = table.identify(path, source.bytes);
    const auto* decoder = dynamic_cast<const Decoder*>(importer);
    if (!decoder)
        return Error{ErrorCode::Unsupported, path, "no importer reads this file as " + named(kind) + "; supported: " + formats(table, kind)};
    if (decoder->kind() != kind)
        return Error{ErrorCode::InvalidValue, path, "is " + named(decoder->kind()) + " (" + std::string(decoder->name()) + "), expected " + named(kind)};
    if (auto error = misnamed(table, path, *decoder)) return *error;
    std::vector<Loss> lost;
    const auto failed = [&](const Error& e) {
        return Error{e.code, at(path, e.path), std::string(decoder->name()) + ": " + e.message};
    };
    auto decoded = decoder->decode(source, settings, lost);
    if (auto* error = std::get_if<Error>(&decoded)) return failed(*error);
    if (auto* model = std::get_if<ModelAsset>(&std::get<Value>(decoded))) leaveUnmapped(*model, lost);
    if (!settings.layer.empty() && decoder->name() != "exr") return failed({ErrorCode::InvalidValue, {}, "has no layers to choose from"});
    if (settings.size != 0 && decoder->name() != "svg") return failed({ErrorCode::InvalidValue, {}, "has a size of its own; { size } is for drawings"});
    if (settings.strict && !lost.empty()) return failed({ErrorCode::Unsupported, lost.front().where, lost.front().what + " (strict)"});
    auto& value = std::get<Value>(decoded);
    if (kindOf(value) != kind) return failed({ErrorCode::InvalidValue, {}, "the importer did not return " + named(kind)});
    if (auto error = std::visit([](const auto& asset) { return validate(asset); }, value)) return failed(*error);
    for (auto& loss : lost) losses.push_back({at(path, loss.where), std::move(loss.what)});
    return decoded;
}

std::vector<std::string> references(const assets::Importers& table, std::string_view path, std::string_view bytes) {
    std::vector<std::string> out;
    const auto* importer = table.identify(path, bytes);
    if (!importer) return out;
    auto scan = importer->scan(bytes);  // An error is reported when the file is decoded.
    if (const auto* found = std::get_if<assets::Scan>(&scan))
        for (const auto& reference : found->references) {
            auto resolved = assets::resolve(path, reference.uri);
            if (auto* name = std::get_if<std::string>(&resolved)) out.push_back(std::move(*name));
        }
    return out;
}

ImageAsset readEmbedded(const Source& source, std::string_view path, std::string_view bytes, const std::string& where,
                        const Settings& settings, std::vector<Loss>& losses) {
    const auto* decoder = dynamic_cast<const Decoder*>(source.table->identify(path, bytes));
    if (!decoder || decoder->kind() != Kind::Image)
        fail(ErrorCode::Unsupported, where, "not an image in a supported format (" + formats(*source.table, Kind::Image) + ")");
    if (auto error = misnamed(*source.table, path, *decoder)) fail(error->code, where, error->message);
    std::vector<Loss> lost;
    auto decoded = decoder->decode({path, bytes, source.file, source.table}, settings, lost);
    const auto inside = [&](const std::string& place) { return place.empty() ? where : where + "/" + place; };
    if (auto* error = std::get_if<Error>(&decoded)) fail(error->code, inside(error->path), error->message);
    for (auto& loss : lost) losses.push_back({inside(loss.where), std::move(loss.what)});
    auto* image = std::get_if<ImageAsset>(&std::get<Value>(decoded));
    if (!image) fail(ErrorCode::InvalidValue, where, "the importer did not return an image");
    return std::move(*image);
}

Status importFile(assets::SourceRoot& root, std::string_view path, const Settings& settings, Output& out) {
    const auto table = standard();
    RootFiles files(root, table);
    auto opened = files.open(path);
    if (auto* error = std::get_if<Error>(&opened)) return *error;
    const auto& source = std::get<Source>(opened);
    const auto* importer = table.identify(path, source.bytes);
    if (!dynamic_cast<const Decoder*>(importer))
        return Error{ErrorCode::Unsupported, std::string(path), "no importer reads this file; supported: " + formats(table)};
    std::vector<Loss> losses;
    auto loaded = load(table, source, importer->kind(), settings, losses);
    if (auto* error = std::get_if<Error>(&loaded)) return *error;
    const std::string key(path);
    auto& value = std::get<Value>(loaded);
    Status failed;
    if (auto* image = std::get_if<ImageAsset>(&value)) failed = out.image(key, std::move(*image));
    else if (auto* model = std::get_if<ModelAsset>(&value)) failed = out.model(key, std::move(*model));
    else if (auto* sound = std::get_if<SoundAsset>(&value)) failed = out.sound(key, std::move(*sound));
    else if (auto* font = std::get_if<FontAsset>(&value)) failed = out.font(key, std::move(*font));
    if (failed) return failed;
    for (auto& loss : losses) out.loss(std::move(loss));
    for (const auto& [name, bytes] : files.files()) out.dependency(name);
    return {};
}

Result<std::vector<std::uint8_t>> findFile(const assets::Importers& table, const content::FileReader& read, std::string_view path) {
    auto exact = read(path);
    const auto missing = [](const auto& result) {
        const auto* err = std::get_if<Error>(&result);
        return err && err->code == ErrorCode::MissingInput;
    };
    if (!missing(exact) || table.find(path)) return exact;
    std::string found;
    for (const auto& importer : table.all()) {
        if (!dynamic_cast<const Decoder*>(importer.get())) continue;
        for (const auto extension : importer->extensions()) {
            const auto name = std::string(path) + std::string(extension);
            auto bytes = read(name);
            if (missing(bytes)) continue;
            if (!found.empty()) return Error{ErrorCode::InvalidValue, std::string(path), "could be " + found + " or " + name + "; write the extension"};
            found = name;
            exact = std::move(bytes);
        }
    }
    return exact;
}

Result<Value> loadFile(assets::SourceRoot& root, std::string_view path, Kind kind, const Settings& settings) {
    const auto table = standard();
    RootFiles files(root, table);
    auto opened = files.open(path);
    if (auto* error = std::get_if<Error>(&opened)) return *error;
    std::vector<Loss> losses;
    return load(table, std::get<Source>(opened), kind, settings, losses);
}

std::vector<float> stereo(const SoundAsset& sound) {
    if (sound.channels <= 2) return sound.samples;
    // WAVE order: left, right, centre, low frequency, then pairs from left to right.
    std::vector<float> out(sound.frames * 2);
    const float side = 1.f / std::sqrt(2.f);
    for (std::uint64_t f = 0; f < sound.frames; ++f) {
        const float* in = &sound.samples[f * sound.channels];
        float left = in[0], right = in[1];
        for (std::uint32_t c = 2; c < sound.channels; ++c) {
            const bool low = c == 3 && sound.channels >= 6;
            if (low) continue;
            // 5 channels have no low one and 7 have one centre at the back, which shifts the pairs.
            const bool shifted = sound.channels == 5 || sound.channels == 7;
            const bool centre = (c == 2 && sound.channels != 4) || (c == 4 && sound.channels == 7);
            const bool toLeft = centre || (c % 2 == (shifted ? 1u : 0u)), toRight = centre || !toLeft;
            if (toLeft) left += in[c] * side;
            if (toRight) right += in[c] * side;
        }
        out[f * 2] = left;
        out[f * 2 + 1] = right;
    }
    return out;
}
}
