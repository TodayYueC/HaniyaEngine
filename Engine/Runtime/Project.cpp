#include <haniya/base/Paths.hpp>
#include <haniya/import/Import.hpp>
#include <haniya/runtime/Project.hpp>
#include "ActionMap.hpp"
#include "ManifestFields.hpp"
#include <iterator>

namespace haniya::runtime {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

std::optional<Error> readLimits(const Json& doc, ProjectLimits& out) {
    if (!doc.contains("limits")) return std::nullopt;
    const auto& limits = doc.at("limits");
    if (!limits.is_object()) return Error{ErrorCode::InvalidValue, "limits", "expected an object"};
    std::optional<std::uint64_t> voices;
    // The most each value can hold once converted to bytes or 32-bit check counts.
    struct Field { const char* name; std::optional<std::uint64_t>* value; std::uint64_t most; };
    const Field fields[] = {
        {"scriptMemoryMiB", &out.scriptMemoryMiB, 1ull << 40}, {"scriptStackKiB", &out.scriptStackKiB, 1ull << 40},
        {"scriptLoadMegaOps", &out.scriptLoadMegaOps, UINT32_MAX / 100}, {"scriptStepMegaOps", &out.scriptStepMegaOps, UINT32_MAX / 100},
        {"resourceMemoryMiB", &out.resourceMemoryMiB, 1ull << 40}, {"voices", &voices, UINT32_MAX},
        {"taskThreads", &out.taskThreads, 4096}};
    for (const auto& [key, value] : limits.items()) {
        const auto* field = std::find_if(std::begin(fields), std::end(fields), [&](const Field& f) { return key == f.name; });
        if (field == std::end(fields)) {
            std::string known;
            for (const auto& f : fields) (known += known.empty() ? "" : ", ") += f.name;
            return Error{ErrorCode::InvalidValue, "limits." + key, "unknown limit; use " + known};
        }
        if (!value.is_number_unsigned() || value.get<std::uint64_t>() < 1 || value.get<std::uint64_t>() > field->most)
            return Error{ErrorCode::OutOfRange, "limits." + key, "expected a whole number from 1 to " + std::to_string(field->most)};
        *field->value = value.get<std::uint64_t>();
    }
    if (voices) out.voices = std::uint32_t(*voices);
    return std::nullopt;
}

std::optional<Error> readBuild(const Json& doc, BuildSettings& out) {
    if (!doc.contains("build")) return std::nullopt;
    const auto& build = doc.at("build");
    if (!build.is_object()) return Error{ErrorCode::InvalidValue, "build", "expected an object"};
    for (const auto& [key, value] : build.items()) {
        if (key == "cache") {
            if (!value.is_string() || value.get<std::string>().empty()) return Error{ErrorCode::InvalidValue, "build.cache", "expected the path of a folder"};
            out.cache = value.get<std::string>();
        } else if (key == "cacheMiB") {
            if (!value.is_number_unsigned() || value.get<std::uint64_t>() > (1ull << 40))
                return Error{ErrorCode::OutOfRange, "build.cacheMiB", "expected a whole number from 0 to " + std::to_string(1ull << 40)};
            out.cacheMiB = value.get<std::uint64_t>();
        } else if (key == "shaderCompiler") {
            if (!value.is_boolean()) return Error{ErrorCode::InvalidValue, "build.shaderCompiler", "expected true or false"};
            out.shaderCompiler = value.get<bool>();
        } else if (key == "formats") {
            if (!value.is_array()) return Error{ErrorCode::InvalidValue, "build.formats", "expected an array of names"};
            for (const auto& name : value) {
                std::string known;
                for (const auto& module : importers::modules()) known += (known.empty() ? "" : ", ") + std::string(module.name);
                const auto all = importers::modules();
                if (!name.is_string() || std::none_of(all.begin(), all.end(), [&](const auto& m) { return m.name == name.get<std::string>(); }))
                    return Error{ErrorCode::InvalidValue, "build.formats", "unknown library " + name.dump() + "; use " + known};
                out.formats.push_back(name.get<std::string>());
            }
        } else if (key == "include") {
            if (!value.is_array()) return Error{ErrorCode::InvalidValue, "build.include", "expected an array of paths"};
            for (const auto& path : value) {
                if (!path.is_string() || !isCleanRelativePath(path.get<std::string>()))
                    return Error{ErrorCode::OutsideRoot, "build.include", "expected clean root-relative paths, got " + path.dump()};
                out.include.push_back(path.get<std::string>());
            }
        } else {
            return Error{ErrorCode::InvalidValue, "build." + key, "unknown setting; use cache, cacheMiB, formats, include, shaderCompiler"};
        }
    }
    return std::nullopt;
}
// "#rrggbb"
std::optional<std::array<float, 3>> readColour(const Json& value) {
    if (!value.is_string()) return {};
    const auto text = value.get<std::string>();
    if (text.size() != 7 || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != text.npos) return {};
    const auto all = std::stoul(text.substr(1), nullptr, 16);
    return std::array{float(all >> 16) / 255, float(all >> 8 & 255) / 255, float(all & 255) / 255};
}
std::optional<Error> readLoading(const Json& window, LoadingPicture& out) {
    if (!window.contains("loading")) return std::nullopt;
    const auto& loading = window.at("loading");
    if (!loading.is_object()) return Error{ErrorCode::InvalidValue, "window.loading", "expected an object"};
    for (const auto& [key, value] : loading.items()) {
        const auto where = "window.loading." + key;
        if (key == "image") {
            if (!value.is_string() || !isCleanRelativePath(value.get<std::string>())) return Error{ErrorCode::OutsideRoot, where, "expected the path of an image in the project"};
            out.image = value.get<std::string>();
        } else if (key == "fit") {
            if (value != "cover" && value != "contain") return Error{ErrorCode::InvalidValue, where, "expected \"cover\" or \"contain\""};
            out.cover = value == "cover";
        } else if (key == "background" || (key == "bar" && value != false)) {
            const auto colour = readColour(value);
            if (!colour) return Error{ErrorCode::InvalidValue, where, key == "bar" ? "expected a colour as \"#rrggbb\", or false for none" : "expected a colour as \"#rrggbb\""};
            if (key == "bar") out.bar = colour;
            else out.background = *colour;
        } else if (key == "bar") {
            out.bar.reset();
        } else {
            return Error{ErrorCode::InvalidValue, where, "unknown setting; use image, fit, background, bar"};
        }
    }
    return std::nullopt;
}
std::optional<Error> readOptimize(const Json& doc, OptimizeSettings& out) {
    if (!doc.contains("optimize")) return std::nullopt;
    const auto& optimize = doc.at("optimize");
    if (!optimize.is_object()) return Error{ErrorCode::InvalidValue, "optimize", "expected an object"};
    for (const auto& [key, value] : optimize.items()) {
        auto* field = key == "levels" ? &out.levels : key == "shareEqual" ? &out.shareEqual : key == "mergeDraws" ? &out.mergeDraws : nullptr;
        if (!field) return Error{ErrorCode::InvalidValue, "optimize." + key, "unknown setting; use levels, shareEqual, mergeDraws"};
        if (!value.is_boolean()) return Error{ErrorCode::InvalidValue, "optimize." + key, "expected true or false"};
        *field = value.get<bool>();
    }
    return std::nullopt;
}
// Authoring tools wrote { version: 2, projectId, entry: <scene id> } before both used one manifest.
bool isAuthorForm(const Json& doc) {
    return doc.is_object() && !doc.contains("format") && doc.contains("projectId") && doc.contains("version") && doc.at("version") == 2;
}

std::optional<Error> readScenes(const Json& doc, const char* start, ProjectManifest& m) {
    const auto entries = [&](const char* list, auto&& each) -> std::optional<Error> {
        if (!doc.contains(list)) return std::nullopt;
        if (!doc.at(list).is_array()) return Error{ErrorCode::InvalidValue, list, "expected an array"};
        for (std::size_t i = 0; i < doc.at(list).size(); ++i) {
            const auto where = std::string(list) + "[" + std::to_string(i) + "]";
            const auto& item = doc.at(list).at(i);
            if (!item.is_object() || !item.contains("id") || !item.at("id").is_string())
                return Error{ErrorCode::InvalidId, where + ".id", "expected nonzero 32-digit lowercase hex ID"};
            if (auto error = each(item, item.at("id").template get<std::string>(), where)) return error;
        }
        return std::nullopt;
    };
    const auto file = [](const Json& item, const std::string& where, std::string& out) -> std::optional<Error> {
        auto path = requireRelPath(item, "path", "", true);
        if (auto* error = std::get_if<Error>(&path)) return Error{error->code, where + ".path", error->message};
        out = std::get<std::string>(path);
        return std::nullopt;
    };
    if (auto error = entries("scenes", [&](const Json& item, const std::string& id, const std::string& where) -> std::optional<Error> {
            auto parsed = base::parseId<SceneId>(id, where + ".id");
            if (auto* error = std::get_if<Error>(&parsed)) return *error;
            SceneEntry entry{std::get<SceneId>(parsed), {}, {}};
            if (std::any_of(m.scenes.begin(), m.scenes.end(), [&](const SceneEntry& s) { return s.id == entry.id; }))
                return Error{ErrorCode::Conflict, where + ".id", "used twice"};
            if (auto error = file(item, where, entry.path)) return error;
            entry.name = base::pathText(base::pathOf(entry.path).stem());
            if (item.contains("name")) {
                if (!item.at("name").is_string() || item.at("name").template get<std::string>().empty()) return Error{ErrorCode::InvalidValue, where + ".name", "expected text"};
                entry.name = item.at("name").template get<std::string>();
            }
            if (std::any_of(m.scenes.begin(), m.scenes.end(), [&](const SceneEntry& s) { return s.name == entry.name; }))
                return Error{ErrorCode::Conflict, where, "two scenes are called " + entry.name + "; give this one another \"name\""};
            m.scenes.push_back(std::move(entry));
            return std::nullopt;
        })) return error;
    if (auto error = entries("assets", [&](const Json& item, const std::string& id, const std::string& where) -> std::optional<Error> {
            auto parsed = base::parseId<AssetId>(id, where + ".id");
            if (auto* error = std::get_if<Error>(&parsed)) return *error;
            AssetEntry entry{std::get<AssetId>(parsed), {}, {}, {}};
            if (std::any_of(m.assets.begin(), m.assets.end(), [&](const AssetEntry& a) { return a.id == entry.id; }))
                return Error{ErrorCode::Conflict, where + ".id", "used twice"};
            for (const auto& [key, dst] : {std::pair{"content", &entry.content}, std::pair{"member", &entry.member}}) {
                if (!item.contains(key)) continue;
                if (!item.at(key).is_string() || item.at(key).template get<std::string>().empty()) return Error{ErrorCode::InvalidValue, where + "." + key, "expected text"};
                *dst = item.at(key).template get<std::string>();
            }
            if (item.contains("path") == !entry.content.empty())
                return Error{ErrorCode::InvalidValue, where, "needs either path, a project file, or content, the key of a defineAsset"};
            if (entry.content.empty())
                if (auto error = file(item, where, entry.path)) return error;
            m.assets.push_back(std::move(entry));
            return std::nullopt;
        })) return error;
    if (m.scenes.empty()) return std::nullopt;
    m.startScene = m.scenes.front().id;
    if (!doc.contains(start)) return std::nullopt;
    if (!doc.at(start).is_string()) return Error{ErrorCode::InvalidId, start, "expected the id of a scene"};
    auto id = base::parseId<SceneId>(doc.at(start).get<std::string>(), start);
    if (auto* error = std::get_if<Error>(&id)) return *error;
    m.startScene = std::get<SceneId>(id);
    if (std::none_of(m.scenes.begin(), m.scenes.end(), [&](const SceneEntry& s) { return s.id == *m.startScene; }))
        return Error{ErrorCode::MissingInput, start, "no scene in scenes has this id"};
    return std::nullopt;
}
std::optional<Error> readBuilt(const Json& doc, std::optional<BuiltContent>& out) {
    if (!doc.contains("built")) return std::nullopt;
    const auto& built = doc.at("built");
    const auto text = [](const Json& j, const char* key) { return j.is_object() && j.contains(key) && j.at(key).is_string() ? j.at(key).get<std::string>() : std::string{}; };
    BuiltContent b{text(built, "content"), text(built, "sha256"), {}};
    if (!isCleanRelativePath(b.content) || b.sha256.size() != 64 || !built.contains("modules") || !built.at("modules").is_array())
        return Error{ErrorCode::Corrupt, "built", "not written by haniya build --out"};
    for (const auto& m : built.at("modules")) b.modules.push_back({text(m, "path"), text(m, "original"), text(m, "text")});
    if (built.contains("scripts")) {
        const auto& s = built.at("scripts");
        b.scripts = BuiltContent::Scripts{text(s, "file"), text(s, "sha256"), text(s, "platform")};
        if (!isCleanRelativePath(b.scripts->file) || b.scripts->sha256.size() != 64) return Error{ErrorCode::Corrupt, "built.scripts", "not written by haniya build --out"};
    }
    if (built.contains("shaders")) {
        const auto& s = built.at("shaders");
        b.shaders = BuiltContent::File{text(s, "file"), text(s, "sha256")};
        if (!isCleanRelativePath(b.shaders->path) || b.shaders->sha256.size() != 64) return Error{ErrorCode::Corrupt, "built.shaders", "not written by haniya build --out"};
    }
    b.shaderCompiler = built.value("shaderCompiler", false);
    if (built.contains("packages")) for (const auto& p : built.at("packages")) b.packages.push_back(text(p, "name"));
    out = std::move(b);
    return std::nullopt;
}
}  // namespace

std::string platformName() {
#if defined(_WIN32)
    std::string out = "windows";
#elif defined(__APPLE__)
    std::string out = "macos";
#else
    std::string out = "linux";
#endif
#if defined(_M_ARM64) || defined(__aarch64__)
    return out + "-arm64";
#else
    return out + "-x64";
#endif
}

bool isCleanRelativePath(std::string_view rel) {
    if (rel.empty() || rel.size() > 512) return false;
    if (rel.front() == '/' || rel.back() == '/') return false;
    if (rel.find('\0') != std::string_view::npos || rel.find('\\') != std::string_view::npos) return false;
    if (rel.find(':') != std::string_view::npos) return false;
    std::size_t pos = 0;
    while (pos <= rel.size()) {
        const auto slash = rel.find('/', pos);
        const auto seg = rel.substr(pos, slash == std::string_view::npos ? rel.size() - pos : slash - pos);
        if (seg.empty() || seg == "." || seg == "..") return false;
        if (slash == std::string_view::npos) break;
        pos = slash + 1;
    }
    return true;
}

// The scripts say so by importing it, which puts its modules among theirs. One without scripts is there to be used.
bool ProjectManifest::uses(const Package& package) const {
    if (package.entry.empty()) return true;
    std::error_code ec;
    return fs::is_regular_file(root / base::pathOf(modulesDir + "/" + package.module()), ec);
}

bool isV2Project(const fs::path& path) {
    std::error_code ec;
    fs::path file = path;
    if (fs::is_directory(file, ec)) file /= "project.haniya";
    if (!fs::is_regular_file(file, ec)) return false;
    auto text = readTextFile(file);
    if (std::holds_alternative<Error>(text)) return false;
    try {
        auto doc = Json::parse(std::get<std::string>(text));
        return isAuthorForm(doc) || (doc.is_object() && doc.contains("format") && doc.at("format").is_number_integer() &&
                                     doc.at("format").get<int>() == 2);
    } catch (...) {
        return false;
    }
}

Result<ProjectManifest> loadProject(const fs::path& path) {
    std::error_code ec;
    fs::path file = path;
    if (fs::is_directory(file, ec)) file /= "project.haniya";
    if (!fs::is_regular_file(file, ec))
        return Error{ErrorCode::MissingInput, base::pathText(file), "project.haniya not found"};

    auto textRes = readTextFile(file);
    if (auto* err = std::get_if<Error>(&textRes)) return *err;

    Json doc;
    try {
        doc = Json::parse(std::get<std::string>(textRes));
    } catch (const std::exception& e) {
        return Error{ErrorCode::Corrupt, base::pathText(file), std::string("invalid JSON: ") + e.what()};
    }
    if (!doc.is_object())
        return Error{ErrorCode::InvalidValue, base::pathText(file), "project manifest must be a JSON object"};
    const bool author = isAuthorForm(doc);
    if (author) {
        doc["format"] = 2;
        doc["id"] = doc.at("projectId");
        doc.erase("version");
        if (!doc.contains("name")) doc["name"] = "Untitled";
    }
    if (!doc.contains("format") || !doc.at("format").is_number_integer() || doc.at("format").get<int>() != 2)
        return Error{ErrorCode::Unsupported, "format", "expected v2 project manifest with format == 2"};

    if (auto err = onlyKnown(doc, "", {"format", "id", "projectId", "name", "version", "entry", "source", "modulesDir", "shadersDir", "assetsDir", "tickHz", "window", "actions", "fonts",
                                       "sounds", "extensions", "packages", "scenes", "startScene", "assets", "limits", "build", "optimize", "built"})) return *err;
    if (!doc.contains("id") || !doc.at("id").is_string())
        return Error{ErrorCode::InvalidId, "id", "project id string is required"};
    auto idRes = base::parseId<ProjectId>(doc.at("id").get<std::string>(), "id");
    if (auto* err = std::get_if<Error>(&idRes)) return *err;

    ProjectManifest m{2, std::get<ProjectId>(idRes)};
    const auto folder = fs::absolute(file).parent_path();  // "project.haniya" alone has no parent.
    m.root = fs::weakly_canonical(folder, ec);
    if (ec) m.root = folder;
    m.manifestPath = m.root / file.filename();

    if (!doc.contains("name") || !doc.at("name").is_string() || doc.at("name").get<std::string>().empty())
        return Error{ErrorCode::InvalidValue, "name", "non-empty project name is required"};
    m.name = doc.at("name").get<std::string>();
    if (doc.contains("version")) {
        if (!doc.at("version").is_string())
            return Error{ErrorCode::InvalidValue, "version", "version must be a string"};
        m.version = doc.at("version").get<std::string>();
    }

    if (auto err = readScenes(doc, author ? "entry" : "startScene", m)) return *err;
    if (!author) {
        auto entryRes = requireRelPath(doc, "entry", "", m.scenes.empty());
        if (auto* err = std::get_if<Error>(&entryRes)) return *err;
        m.entry = std::get<std::string>(entryRes);
    }

    auto modDirRes = requireRelPath(doc, "modulesDir", "dist", false);
    if (auto* err = std::get_if<Error>(&modDirRes)) return *err;
    m.modulesDir = std::get<std::string>(modDirRes);

    auto shDirRes = requireRelPath(doc, "shadersDir", "Shaders", false);
    if (auto* err = std::get_if<Error>(&shDirRes)) return *err;
    m.shadersDir = std::get<std::string>(shDirRes);

    auto asDirRes = requireRelPath(doc, "assetsDir", "Assets", false);
    if (auto* err = std::get_if<Error>(&asDirRes)) return *err;
    m.assetsDir = std::get<std::string>(asDirRes);

    if (doc.contains("source")) {
        auto srcRes = requireRelPath(doc, "source", "", false);
        if (auto* err = std::get_if<Error>(&srcRes)) return *err;
        m.source = std::get<std::string>(srcRes);
    }
    if (doc.contains("tickHz")) {
        if (!doc.at("tickHz").is_number_integer() || doc.at("tickHz").get<int>() <= 0 || doc.at("tickHz").get<int>() > 1000)
            return Error{ErrorCode::OutOfRange, "tickHz", "tickHz must be in 1..1000"};
        m.tickHz = static_cast<std::uint32_t>(doc.at("tickHz").get<int>());
    }
    m.window.title = m.name;
    if (doc.contains("window")) {
        if (!doc.at("window").is_object())
            return Error{ErrorCode::InvalidValue, "window", "window must be a JSON object"};
        const auto& w = doc.at("window");
        if (auto err = onlyKnown(w, "window.", {"title", "width", "height", "resizable", "fullscreen", "vsync", "maxFps", "loading"})) return *err;
        if (w.contains("title")) {
            if (!w.at("title").is_string())
                return Error{ErrorCode::InvalidValue, "window.title", "title must be a string"};
            m.window.title = w.at("title").get<std::string>();
        }
        if (w.contains("width")) {
            const auto& val = w.at("width");
            if (!val.is_number_integer())
                return Error{ErrorCode::InvalidValue, "window.width", "width must be an integer"};
            const bool out = val.is_number_unsigned()
                ? (val.get<std::uint64_t>() < 1 || val.get<std::uint64_t>() > 16384)
                : (val.get<std::int64_t>() < 1 || val.get<std::int64_t>() > 16384);
            if (out) return Error{ErrorCode::OutOfRange, "window.width", "width must be 1..16384"};
            m.window.width = static_cast<std::uint32_t>(val.is_number_unsigned() ? val.get<std::uint64_t>()
                                                                                 : static_cast<std::uint64_t>(val.get<std::int64_t>()));
        }
        if (w.contains("height")) {
            const auto& val = w.at("height");
            if (!val.is_number_integer())
                return Error{ErrorCode::InvalidValue, "window.height", "height must be an integer"};
            const bool out = val.is_number_unsigned()
                ? (val.get<std::uint64_t>() < 1 || val.get<std::uint64_t>() > 16384)
                : (val.get<std::int64_t>() < 1 || val.get<std::int64_t>() > 16384);
            if (out) return Error{ErrorCode::OutOfRange, "window.height", "height must be 1..16384"};
            m.window.height = static_cast<std::uint32_t>(val.is_number_unsigned() ? val.get<std::uint64_t>()
                                                                                  : static_cast<std::uint64_t>(val.get<std::int64_t>()));
        }
        if (w.contains("resizable")) {
            if (!w.at("resizable").is_boolean())
                return Error{ErrorCode::InvalidValue, "window.resizable", "resizable must be a boolean"};
            m.window.resizable = w.at("resizable").get<bool>();
        }
        for (const auto& [key, dst] : {std::pair{"fullscreen", &m.window.fullscreen}, std::pair{"vsync", &m.window.vsync}}) {
            if (!w.contains(key)) continue;
            if (!w.at(key).is_boolean())
                return Error{ErrorCode::InvalidValue, std::string("window.") + key, "expected true or false"};
            *dst = w.at(key).get<bool>();
        }
        if (w.contains("maxFps")) {
            if (!w.at("maxFps").is_number() || !(w.at("maxFps").get<float>() >= 0))
                return Error{ErrorCode::InvalidValue, "window.maxFps", "expected 0 (no limit) or a frame rate"};
            m.window.maxFps = w.at("maxFps").get<float>();
        }
        if (auto err = readLoading(w, m.window.loading)) return *err;
    }
    if (auto err = readLimits(doc, m.limits)) return *err;
    if (auto err = readBuild(doc, m.build)) return *err;
    if (auto err = readOptimize(doc, m.optimize)) return *err;
    if (auto err = readBuilt(doc, m.built)) return *err;
    auto readMap = [&](const char* key, std::map<std::string, std::string>& dst) -> std::optional<Error> {
        if (!doc.contains(key)) return std::nullopt;
        if (!doc.at(key).is_object()) return Error{ErrorCode::InvalidValue, key, "expected object map"};
        for (auto it = doc.at(key).begin(); it != doc.at(key).end(); ++it) {
            if (!it.value().is_string() || !isCleanRelativePath(it.value().get<std::string>()))
                return Error{ErrorCode::OutsideRoot, std::string(key) + "." + it.key(), "expected clean root-relative path"};
            dst[it.key()] = it.value().get<std::string>();
        }
        return std::nullopt;
    };
    if (auto err = readMap("fonts", m.fonts)) return *err;
    if (auto err = readMap("sounds", m.sounds)) return *err;
    if (doc.contains("actions")) {
        auto actions = parseBindings(doc.at("actions").dump(), "actions");
        if (auto* err = std::get_if<Error>(&actions)) return *err;
        m.actions = std::get<ActionMap::Map>(std::move(actions));
    }

    std::vector<extensions::ExtensionFile> own;
    if (doc.contains("extensions")) {
        if (!doc.at("extensions").is_array())
            return Error{ErrorCode::InvalidValue, "extensions", "expected array of clean root-relative paths"};
        for (std::size_t i = 0; i < doc.at("extensions").size(); ++i) {
            const auto& item = doc.at("extensions").at(i);
            if (!item.is_string())
                return Error{ErrorCode::InvalidValue, "extensions[" + std::to_string(i) + "]", "expected string path"};
            const std::string rel = item.get<std::string>();
            if (!isCleanRelativePath(rel))
                return Error{ErrorCode::OutsideRoot, "extensions[" + std::to_string(i) + "]", "extension path escapes project root"};
            own.push_back({m.root, rel});
        }
    }
    if (doc.contains("packages")) {
        std::map<std::string, std::string> wanted;
        if (!doc.at("packages").is_object()) return Error{ErrorCode::InvalidValue, "packages", "expected names with versions, such as {\"@haniya/physics-jolt\": \"^1.0\"}"};
        for (const auto& [name, range] : doc.at("packages").items()) {
            if (!range.is_string() || !isRange(range.get<std::string>())) return Error{ErrorCode::InvalidValue, "packages." + name, "expected a version such as \"^1.2\", \"1\" or \"*\""};
            wanted[name] = range.get<std::string>();
        }
        auto found = resolvePackages(m.root, wanted);
        if (auto* error = std::get_if<Error>(&found)) return *error;
        m.packages = std::get<std::vector<Package>>(std::move(found));
        for (const auto& p : m.packages)
            if (!p.library.empty() && m.uses(p)) m.extensions.push_back({p.folder, p.library, p.name});
    }
    m.extensions.insert(m.extensions.end(), own.begin(), own.end());

    return m;
}
}  // namespace haniya::runtime
