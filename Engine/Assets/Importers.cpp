#include <haniya/assets/Importer.hpp>
#include "Json.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <set>

namespace haniya::assets {
using base::ErrorCode;

std::string_view kindName(Kind kind) noexcept {
    switch (kind) {
    case Kind::Scene: return "scene";
    case Kind::Model: return "model";
    case Kind::Image: return "image";
    case Kind::Sound: return "sound";
    case Kind::Script: return "script";
    case Kind::Shader: return "shader";
    case Kind::Buffer: return "buffer";
    case Kind::MaterialLibrary: return "material-library";
    }
    return "unknown";
}

std::string extension(std::string_view path) {
    const auto slash = path.rfind('/');
    const auto dot = path.rfind('.');
    if (dot == path.npos || (slash != path.npos && dot < slash)) return {};
    std::string ext(path.substr(dot));
    for (auto& c : ext) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return ext;
}

Result<bool> Importers::add(std::unique_ptr<Importer> importer) {
    if (!importer) return Error{ErrorCode::InvalidValue, {}, "null importer"};
    for (const auto& other : importers_) {
        if (other->name() == importer->name())
            return Error{ErrorCode::Conflict, std::string(importer->name()), "importer already registered"};
        for (const auto ext : importer->extensions()) {
            const auto taken = other->extensions();
            if (std::find(taken.begin(), taken.end(), ext) != taken.end())
                return Error{ErrorCode::Conflict, std::string(importer->name()),
                             std::string(ext) + " already belongs to " + std::string(other->name())};
        }
    }
    importers_.push_back(std::move(importer));
    return true;
}

const Importer* Importers::find(std::string_view path) const {
    const auto ext = extension(path);
    if (ext.empty()) return nullptr;
    for (const auto& importer : importers_) {
        const auto list = importer->extensions();
        if (std::find(list.begin(), list.end(), ext) != list.end()) return importer.get();
    }
    return nullptr;
}

namespace {
Error corrupt(std::string field, std::string message) { return {ErrorCode::Corrupt, std::move(field), std::move(message)}; }

// Keeps subresource keys unique within one file.
class Parts {
public:
    explicit Parts(Scan& scan) : scan_(scan) {}
    void add(std::string kind, const std::string& name, std::uint32_t index) {
        // Appends rather than operator+: GCC 12 reports a false -Wrestrict on the latter.
        std::string key = kind;
        key += '/';
        if (name.empty()) {
            key += '#';
            key += std::to_string(index);
        } else {
            key += name;
        }
        if (!keys_.insert(key).second) {
            key += '#';
            key += std::to_string(index);
            keys_.insert(key);
        }
        scan_.subresources.push_back({std::move(key), std::move(kind), name, index});
    }

private:
    Scan& scan_;
    std::set<std::string> keys_;
};

// Fixed-extension importer whose scan is a function of the bytes.
class Simple final : public Importer {
public:
    using Fn = std::function<Result<Scan>(std::string_view)>;
    Simple(std::string_view name, Kind kind, std::vector<std::string_view> extensions, std::uint64_t head, Fn fn)
        : name_(name), kind_(kind), extensions_(std::move(extensions)), head_(head), fn_(std::move(fn)) {}
    std::string_view name() const noexcept override { return name_; }
    std::uint32_t version() const noexcept override { return 1; }
    Kind kind() const noexcept override { return kind_; }
    std::vector<std::string_view> extensions() const override { return extensions_; }
    std::uint64_t head() const noexcept override { return head_; }
    Result<Scan> scan(std::string_view bytes) const override { return fn_(bytes); }

private:
    std::string_view name_;
    Kind kind_;
    std::vector<std::string_view> extensions_;
    std::uint64_t head_;
    Fn fn_;
};

// Leaf input checked by its leading bytes only.
Simple::Fn signature(std::string_view what, std::function<bool(std::string_view)> matches) {
    return [what, matches = std::move(matches)](std::string_view bytes) -> Result<Scan> {
        if (!matches(bytes)) return corrupt({}, "content is not " + std::string(what));
        return Scan{};
    };
}

Simple::Fn leaf() {
    return [](std::string_view) -> Result<Scan> { return Scan{}; };
}

std::string location(std::string_view base, std::string_view key) { return std::string(base) + "/" + std::string(key); }

Result<Scan> sceneV1(std::string_view bytes) {
    auto parsed = json::parse(bytes);
    if (auto* error = std::get_if<Error>(&parsed)) return *error;
    const auto& doc = std::get<json::Value>(parsed);
    const auto* version = doc.find("version");
    const auto* entities = doc.find("entities");
    if (!version || !version->isNumber() || version->number() != 1 || !entities || !entities->isArray())
        return Error{ErrorCode::Unsupported, {}, "not a version 1 scene"};
    Scan scan;
    Parts parts(scan);
    std::uint32_t index = 0;
    for (const auto& entity : entities->array()) {
        const auto* id = entity.find("id");
        const std::string name = id && id->isString() ? id->string() : std::string{};
        std::string base = "entities/";
        if (name.empty()) {
            base += '#';
            base += std::to_string(index);
        } else {
            base += name;
        }
        parts.add("entity", name, index++);
        for (const auto& [key, kind] : {std::pair{"model", Kind::Model}, std::pair{"texture", Kind::Image}}) {
            const auto* value = entity.find(key);
            if (!value || value->isNull()) continue;
            if (!value->isString()) return corrupt(location(base, key), "expected a path string");
            scan.references.push_back({location(base, key), value->string(), kind});
        }
    }
    if (const auto* script = doc.find("script"); script && !script->isNull()) {
        if (!script->isString()) return corrupt("script", "expected a path string");
        scan.references.push_back({"script", script->string(), Kind::Script});
    }
    if (const auto* audio = doc.find("audio"); audio && audio->isObject()) {
        for (const auto& [cue, value] : audio->object()) {
            if (value.isNull()) continue;
            const auto* path = value.find("path");
            if (!path || !path->isString()) return corrupt("audio/" + cue + "/path", "expected a path string");
            scan.references.push_back({"audio/" + cue + "/path", path->string(), Kind::Sound});
        }
    }
    return scan;
}

Result<std::string> percentDecode(std::string_view uri, const std::string& field) {
    std::string out;
    for (std::size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] != '%') {
            out += uri[i];
            continue;
        }
        auto digit = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        if (i + 2 >= uri.size()) return corrupt(field, "invalid percent escape");
        const int high = digit(uri[i + 1]), low = digit(uri[i + 2]);
        if (high < 0 || low < 0) return corrupt(field, "invalid percent escape");
        out += char(high * 16 + low);
        i += 2;
    }
    return out;
}

Result<std::optional<std::uint64_t>> count(const json::Value& object, const char* key, const std::string& field) {
    const auto* value = object.find(key);
    if (!value) return std::optional<std::uint64_t>{};
    if (!value->isNumber() || value->number() < 0 || value->number() > 9007199254740991.0 ||
        std::floor(value->number()) != value->number())
        return corrupt(field + "/" + key, "expected a non-negative integer");
    return std::optional<std::uint64_t>(static_cast<std::uint64_t>(value->number()));
}

// Shared by .gltf and .glb. `bin` is the GLB binary chunk size when present.
Result<Scan> gltf(std::string_view text, bool glb, std::optional<std::uint64_t> bin) {
    auto parsed = json::parse(text);
    if (auto* error = std::get_if<Error>(&parsed)) return *error;
    const auto& doc = std::get<json::Value>(parsed);
    const auto* asset = doc.find("asset");
    const auto* version = asset ? asset->find("version") : nullptr;
    if (!version || !version->isString() || !version->string().starts_with("2."))
        return Error{ErrorCode::Unsupported, "asset/version", "only glTF 2.x is supported"};
    Scan scan;
    auto external = [&](const char* group, Kind kind, bool sized) -> std::optional<Error> {
        const auto* list = doc.find(group);
        if (!list) return {};
        if (!list->isArray()) return corrupt(group, "expected an array");
        std::uint32_t i = 0;
        for (const auto& item : list->array()) {
            const auto field = std::string(group) + "/" + std::to_string(i);
            std::optional<std::uint64_t> length;
            if (sized) {
                auto bytes = count(item, "byteLength", field);
                if (auto* error = std::get_if<Error>(&bytes)) return *error;
                length = std::get<std::optional<std::uint64_t>>(bytes);
                if (!length) return corrupt(field + "/byteLength", "missing byteLength");
            }
            const auto* uri = item.find("uri");
            if (!uri) {
                if (sized && !(glb && i == 0)) return corrupt(field, "buffer without uri outside a GLB");
                if (sized && (!bin || *bin < *length)) return corrupt(field, "GLB binary chunk is shorter than byteLength");
                ++i;
                continue;
            }
            if (!uri->isString()) return corrupt(field + "/uri", "expected a string");
            const auto& raw = uri->string();
            if (raw.starts_with("data:")) {
                ++i;
                continue;
            }
            if (raw.find("://") != raw.npos || raw.starts_with("//"))
                return Error{ErrorCode::Unsupported, field + "/uri", "external URL " + raw};
            auto decoded = percentDecode(raw, field + "/uri");
            if (auto* error = std::get_if<Error>(&decoded)) return *error;
            scan.references.push_back({field + "/uri", std::get<std::string>(decoded), kind, length});
            ++i;
        }
        return {};
    };
    if (auto error = external("buffers", Kind::Buffer, true)) return *error;
    if (auto error = external("images", Kind::Image, false)) return *error;
    Parts parts(scan);
    for (const auto& [group, kind] : std::array{std::pair{"scenes", "scene"}, std::pair{"nodes", "node"},
                                                std::pair{"meshes", "mesh"}, std::pair{"materials", "material"},
                                                std::pair{"images", "image"}, std::pair{"skins", "skin"},
                                                std::pair{"animations", "animation"}, std::pair{"cameras", "camera"}}) {
        const auto* list = doc.find(group);
        if (!list || !list->isArray()) continue;
        std::uint32_t i = 0;
        for (const auto& item : list->array()) {
            const auto* name = item.find("name");
            parts.add(kind, name && name->isString() ? name->string() : std::string{}, i++);
        }
    }
    return scan;
}

std::uint32_t le32(std::string_view bytes, std::size_t at) {
    std::uint32_t value = 0;
    for (int k = 3; k >= 0; --k) value = (value << 8) | static_cast<unsigned char>(bytes[at + std::size_t(k)]);
    return value;
}

Result<Scan> glb(std::string_view bytes) {
    if (bytes.size() < 20 || bytes.substr(0, 4) != "glTF") return corrupt({}, "missing GLB header");
    if (le32(bytes, 4) != 2) return Error{ErrorCode::Unsupported, {}, "GLB container version " + std::to_string(le32(bytes, 4))};
    if (le32(bytes, 8) != bytes.size()) return corrupt({}, "GLB length field does not match the file size");
    const std::uint64_t json = le32(bytes, 12);
    if (bytes.substr(16, 4) != std::string_view("JSON", 4) || json > bytes.size() - 20)
        return corrupt({}, "missing or oversized GLB JSON chunk");
    std::optional<std::uint64_t> bin;
    const auto next = 20 + json;
    if (next < bytes.size()) {
        if (bytes.size() - next < 8 || bytes.substr(next + 4, 4) != std::string_view("BIN\0", 4))
            return corrupt({}, "invalid GLB chunk after JSON");
        bin = le32(bytes, next);
        if (*bin > bytes.size() - next - 8) return corrupt({}, "GLB binary chunk exceeds the file");
    }
    return gltf(bytes.substr(20, json), true, bin);
}

// Splits one text line into whitespace-separated tokens.
std::vector<std::string_view> tokens(std::string_view line) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        const auto start = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t') ++i;
        if (i > start) out.push_back(line.substr(start, i - start));
    }
    return out;
}

template<class Fn>
void lines(std::string_view text, Fn&& each) {
    std::size_t start = 0;
    std::uint32_t number = 1;
    while (start <= text.size()) {
        auto end = text.find('\n', start);
        auto line = text.substr(start, end == text.npos ? text.npos : end - start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (const auto hash = line.find('#'); hash != line.npos) line = line.substr(0, hash);
        each(number++, tokens(line));
        if (end == text.npos) break;
        start = end + 1;
    }
}

Result<Scan> obj(std::string_view text) {
    Scan scan;
    Parts parts(scan);
    std::uint32_t objects = 0, groups = 0;
    lines(text, [&](std::uint32_t number, const std::vector<std::string_view>& words) {
        if (words.empty()) return;
        const auto field = "line " + std::to_string(number);
        if (words[0] == "mtllib")
            for (std::size_t i = 1; i < words.size(); ++i) scan.references.push_back({field, std::string(words[i]), Kind::MaterialLibrary});
        else if (words[0] == "o") parts.add("object", words.size() > 1 ? std::string(words[1]) : std::string{}, objects++);
        else if (words[0] == "g") parts.add("group", words.size() > 1 ? std::string(words[1]) : std::string{}, groups++);
    });
    return scan;
}

Result<Scan> mtl(std::string_view text) {
    static const std::set<std::string_view> maps{"map_ka", "map_kd", "map_ks", "map_ke", "map_ns", "map_d", "map_bump",
                                                 "bump", "disp", "decal", "norm", "map_pr", "map_pm", "map_ps", "refl"};
    Scan scan;
    Parts parts(scan);
    std::uint32_t materials = 0;
    std::optional<Error> error;
    lines(text, [&](std::uint32_t number, const std::vector<std::string_view>& words) {
        if (words.empty() || error) return;
        std::string op(words[0]);
        for (auto& c : op) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        const auto field = "line " + std::to_string(number);
        if (op == "newmtl") parts.add("material", words.size() > 1 ? std::string(words[1]) : std::string{}, materials++);
        else if (maps.contains(op)) {
            // Options precede the file name, which is the last token.
            if (words.size() < 2) error = corrupt(field, "texture map without a file");
            else scan.references.push_back({field, std::string(words.back()), Kind::Image});
        }
    });
    if (error) return *error;
    return scan;
}

bool startsWith(std::string_view bytes, std::string_view prefix) { return bytes.substr(0, prefix.size()) == prefix; }
}

Importers Importers::standard() {
    Importers set;
    auto add = [&](std::string_view name, Kind kind, std::vector<std::string_view> exts, std::uint64_t head, Simple::Fn fn) {
        (void)set.add(std::make_unique<Simple>(name, kind, std::move(exts), head, std::move(fn)));
    };
    add("scene-v1", Kind::Scene, {".json"}, 0, sceneV1);
    add("gltf", Kind::Model, {".gltf"}, 0, [](std::string_view text) { return gltf(text, false, {}); });
    add("glb", Kind::Model, {".glb"}, 0, glb);
    add("obj", Kind::Model, {".obj"}, 0, obj);
    add("mtl", Kind::MaterialLibrary, {".mtl"}, 0, mtl);
    add("png", Kind::Image, {".png"}, 8, signature("a PNG image", [](auto b) { return startsWith(b, "\x89PNG\r\n\x1a\n"); }));
    add("jpeg", Kind::Image, {".jpg", ".jpeg"}, 3, signature("a JPEG image", [](auto b) { return startsWith(b, "\xFF\xD8\xFF"); }));
    add("bmp", Kind::Image, {".bmp"}, 2, signature("a BMP image", [](auto b) { return startsWith(b, "BM"); }));
    add("gif", Kind::Image, {".gif"}, 6, signature("a GIF image", [](auto b) { return startsWith(b, "GIF87a") || startsWith(b, "GIF89a"); }));
    // TGA has no leading signature; only its 18-byte header size is checked here.
    add("tga", Kind::Image, {".tga"}, 18, signature("a TGA image", [](auto b) { return b.size() >= 18; }));
    add("wav", Kind::Sound, {".wav"}, 12, signature("a RIFF WAVE sound", [](auto b) {
            return startsWith(b, "RIFF") && b.size() >= 12 && b.substr(8, 4) == "WAVE"; }));
    add("mp3", Kind::Sound, {".mp3"}, 3, signature("an MP3 sound", [](auto b) {
            return startsWith(b, "ID3") || (b.size() >= 2 && static_cast<unsigned char>(b[0]) == 0xFF &&
                                            (static_cast<unsigned char>(b[1]) & 0xE0) == 0xE0); }));
    add("ogg", Kind::Sound, {".ogg"}, 4, signature("an Ogg sound", [](auto b) { return startsWith(b, "OggS"); }));
    add("flac", Kind::Sound, {".flac"}, 4, signature("a FLAC sound", [](auto b) { return startsWith(b, "fLaC"); }));
    add("lua", Kind::Script, {".lua"}, 1, leaf());
    add("glsl", Kind::Shader, {".glsl"}, 1, leaf());
    add("buffer", Kind::Buffer, {".bin"}, 1, leaf());
    return set;
}
}
