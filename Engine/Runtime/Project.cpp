#include <haniya/runtime/Project.hpp>
#include "ActionMap.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>

namespace haniya::runtime {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

Result<std::string> readTextFile(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return Error{ErrorCode::MissingInput, file.string(), "cannot open file"};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

Result<std::string> requireRelPath(const Json& obj, const char* key, const std::string& fallback, bool required) {
    if (!obj.contains(key)) {
        if (required) return Error{ErrorCode::MissingInput, key, std::string("missing required field: ") + key};
        return fallback;
    }
    if (!obj.at(key).is_string()) return Error{ErrorCode::InvalidValue, key, "expected relative path string"};
    const std::string val = obj.at(key).get<std::string>();
    if (!isCleanRelativePath(val))
        return Error{ErrorCode::OutsideRoot, key, "path must be a clean root-relative POSIX path"};
    return val;
}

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
        {"resourceMemoryMiB", &out.resourceMemoryMiB, 1ull << 40}, {"voices", &voices, UINT32_MAX}};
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
        } else {
            return Error{ErrorCode::InvalidValue, "build." + key, "unknown setting; use cache, cacheMiB"};
        }
    }
    return std::nullopt;
}
}  // namespace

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

bool isV2Project(const fs::path& path) {
    std::error_code ec;
    fs::path file = path;
    if (fs::is_directory(file, ec)) file /= "project.haniya";
    if (!fs::is_regular_file(file, ec)) return false;
    auto text = readTextFile(file);
    if (std::holds_alternative<Error>(text)) return false;
    try {
        auto doc = Json::parse(std::get<std::string>(text));
        return doc.is_object() && doc.contains("format") && doc.at("format").is_number_integer() &&
               doc.at("format").get<int>() == 2;
    } catch (...) {
        return false;
    }
}

Result<ProjectManifest> loadProject(const fs::path& path) {
    std::error_code ec;
    fs::path file = path;
    if (fs::is_directory(file, ec)) file /= "project.haniya";
    if (!fs::is_regular_file(file, ec))
        return Error{ErrorCode::MissingInput, file.string(), "project.haniya not found"};

    auto textRes = readTextFile(file);
    if (auto* err = std::get_if<Error>(&textRes)) return *err;

    Json doc;
    try {
        doc = Json::parse(std::get<std::string>(textRes));
    } catch (const std::exception& e) {
        return Error{ErrorCode::Corrupt, file.string(), std::string("invalid JSON: ") + e.what()};
    }
    if (!doc.is_object())
        return Error{ErrorCode::InvalidValue, file.string(), "project manifest must be a JSON object"};
    if (!doc.contains("format") || !doc.at("format").is_number_integer() || doc.at("format").get<int>() != 2)
        return Error{ErrorCode::Unsupported, "format", "expected v2 project manifest with format == 2"};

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

    auto entryRes = requireRelPath(doc, "entry", "", true);
    if (auto* err = std::get_if<Error>(&entryRes)) return *err;
    m.entry = std::get<std::string>(entryRes);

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
    }
    if (auto err = readLimits(doc, m.limits)) return *err;
    if (auto err = readBuild(doc, m.build)) return *err;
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
            m.extensions.push_back(rel);
        }
    }

    return m;
}
}  // namespace haniya::runtime
