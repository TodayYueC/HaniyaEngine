#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include "Scene.hpp"
#include "Formats.hpp"
#include "Script.hpp"
#include "Document.hpp"
#include "AssetPath.hpp"
#include "Hierarchy.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

namespace haniya {
namespace {
using Json = nlohmann::json;
namespace fs = std::filesystem;

void require(bool valid, const std::string& message) {
    if (!valid) throw std::invalid_argument(message);
}

void fields(const Json& value, const std::string& where,
            std::initializer_list<std::string_view> allowed) {
    require(value.is_object(), where + " must be an object");
    for (const auto& [key, item] : value.items()) {
        require(std::find(allowed.begin(), allowed.end(), key) != allowed.end(),
                where + ": unknown field " + key);
    }
}

const Json& field(const Json& value, const char* key, const std::string& where) {
    require(value.contains(key), where + ": missing " + key);
    return value.at(key);
}

std::string text(const Json& value, const char* key, const std::string& where) {
    const auto& item = field(value, key, where);
    require(item.is_string(), where + "." + key + " must be a string");
    auto result = item.get<std::string>();
    require(result.find_first_not_of(" \t\r\n") != std::string::npos,
            where + "." + key + " must not be blank");
    return result;
}

std::uint64_t integer(const Json& value, const char* key, const std::string& where) {
    const auto& item = field(value, key, where);
    require(item.is_number_unsigned() ||
            (item.is_number_integer() && item.get<std::int64_t>() >= 0),
            where + "." + key + " must be a nonnegative integer");
    return item.get<std::uint64_t>();
}

Vec3 vector3(const Json& value, const std::string& where) {
    require(value.is_array() && value.size() == 3, where + " must have three components");
    Vec3 result{};
    for (std::size_t i = 0; i < result.size(); ++i) {
        require(value[i].is_number(), where + " must contain numbers");
        const double n = value[i].get<double>();
        require(std::isfinite(n) && std::abs(n) <= std::numeric_limits<float>::max(),
                where + " component outside finite float range");
        result[i] = static_cast<float>(n);
    }
    return result;
}

CameraRig parseCamera(const Json& value) {
    fields(value, "camera", {"position","target","projection","fov","span","follow"});
    CameraRig rig;
    if (value.contains("position")) rig.position = vector3(value.at("position"), "camera.position");
    if (value.contains("target")) rig.target = vector3(value.at("target"), "camera.target");
    if (value.contains("projection")) {
        const auto mode = text(value, "projection", "camera");
        require(mode == "perspective" || mode == "orthographic", "invalid camera.projection");
        rig.orthographic = mode == "orthographic";
    }
    if (value.contains("follow") && !value.at("follow").is_null())
        rig.follow = text(value, "follow", "camera");
    auto number = [&](const char* key, float& result, double low, double high) {
        if (!value.contains(key)) return;
        const auto& v = value.at(key);
        require(v.is_number() && v.get<double>() >= low && v.get<double>() <= high,
                std::string("camera.") + key + " out of range");
        result = v.get<float>();
    };
    number("fov", rig.fov, 1, 175);
    number("span", rig.span, 0.001, 1000000);
    return rig;
}

SpriteSheet parseSheet(const Json& value, const std::string& where) {
    fields(value, where, {"columns","rows","idle","move","faceMotion"});
    SpriteSheet sheet;
    const auto columns = integer(value,"columns",where), rows = integer(value,"rows",where);
    require(columns && columns <= 8192 && rows && rows <= 8192, where + ": expected grid dimensions 1..8192");
    sheet.columns = unsigned(columns);
    sheet.rows = unsigned(rows);
    const auto capacity = columns * rows;
    auto clip = [&](const char* name) {
        const auto& item = field(value,name,where);
        const auto path = where + "." + name;
        fields(item,path,{"first","count","ticks"});
        const auto first = integer(item,"first",path), count = integer(item,"count",path);
        const auto ticks = integer(item,"ticks",path);
        require(first < capacity && count && count <= capacity-first, path + ": frames outside atlas");
        require(ticks && ticks <= 36000, path + ".ticks must be 1..36000");
        return Clip{unsigned(first),unsigned(count),unsigned(ticks)};
    };
    sheet.idle = clip("idle");
    if (value.contains("move")) sheet.move = clip("move");
    if (value.contains("faceMotion")) {
        require(value.at("faceMotion").is_boolean(), where + ".faceMotion must be boolean");
        sheet.faceMotion = value.at("faceMotion").get<bool>();
    }
    return sheet;
}

void validateReference(const std::string& name, const std::string& where, std::string extension) {
    const auto path = assetPath(name);
    require(!extension.empty(),where + ": unsupported asset format: " + name);
    require((extension!=".lua" || name.ends_with(extension)) && name.find_first_of("\\:") == std::string::npos &&
            name.find('\0') == std::string::npos && !path.has_root_path() &&
            name.find("//") == std::string::npos, where + " requires relative/path" + extension);
    for (const auto& part : path)
        require(part != "." && part != ".." && !part.empty() &&
                part.native().back() != ' ' && part.native().back() != '.',
                where + " contains invalid path component");
}

constexpr std::array cueNames{"none","collect","finish","hazard"};

void updateCues(AudioCues& cues, const Json& value) {
    fields(value,"audio",{"collect","finish","hazard"});
    for (std::size_t i = 1; i < cues.size(); ++i) {
        const auto key = cueNames[i];
        if (!value.contains(key)) continue;
        const auto& entry = value.at(key);
        auto& cue = cues[i];
        cue = {};
        if (entry.is_null()) continue;
        const auto where = std::string("audio.") + key;
        fields(entry,where,{"path","gain","pan"});
        cue.path = text(entry,"path",where);
        validateReference(cue.path,where+".path",audioFormat(cue.path));
        for (auto prop : {"gain","pan"}) {
            if (!entry.contains(prop)) continue;
            const auto& n = entry.at(prop);
            const bool gain = std::string_view(prop) == "gain";
            require(n.is_number() && n.get<double>() >= (gain ? 0 : -1) && n.get<double>() <= 1,
                    where + "." + prop + " out of range");
            (gain ? cue.gain : cue.pan) = n.get<float>();
        }
    }
}

Entity entity(const Json& value, const std::string& where) {
    fields(value, where, {"id", "kind", "position", "size", "velocity", "color", "body", "parent", "trigger", "texture", "model", "animation", "rotation"});
    Entity e;
    e.id = text(value, "id", where);
    if (value.contains("parent") && !value.at("parent").is_null())
        e.parent = text(value, "parent", where);
    e.kind = text(value, "kind", where);
    require(e.kind == "box" || e.kind == "sphere" || e.kind == "rect" || e.kind == "disc",
            where + ": invalid kind " + e.kind);
    auto reference = [&](const char* key, const char* kind, auto format) -> std::string {
        if (!value.contains(key) || value.at(key).is_null()) return {};
        auto name = text(value, key, where);
        require(e.kind == kind, where + "." + key + " requires " + kind);
        validateReference(name,where+"."+key,format(name));
        return name;
    };
    e.texture = reference("texture", "rect", imageFormat);
    e.model = reference("model", "box", modelFormat);
    if (value.contains("animation") && !value.at("animation").is_null()) {
        require(!e.texture.empty(), where + ".animation requires a texture");
        e.animation = std::make_shared<const SpriteSheet>(parseSheet(value.at("animation"),where+".animation"));
        e.pose.frame = e.animation->idle.first;
    }
    e.position = vector3(field(value, "position", where), where + ".position");
    if (value.contains("rotation")) {
        e.rotation = vector3(value.at("rotation"),where+".rotation");
        require(!e.flat() || (e.rotation[0] == 0 && e.rotation[1] == 0),
                where + ".rotation: 2D objects only rotate around Z");
    }
    e.size = vector3(field(value, "size", where), where + ".size");
    for (float size : e.size) require(size > 0, where + ".size must be positive");
    if (value.contains("velocity")) e.velocity = vector3(value.at("velocity"), where + ".velocity");
    if (value.contains("body")) {
        const auto mode = text(value, "body", where);
        if (mode == "static") e.body = Body::Static;
        else if (mode == "kinematic") e.body = Body::Kinematic;
        else require(mode == "none", where + ".body must be none, static or kinematic");
        require(e.body != Body::Static || (e.velocity == Vec3{} && e.id != "player"),
                where + ": static body cannot have velocity or be player");
    }
    if (value.contains("trigger")) {
        const auto mode = text(value, "trigger", where);
        if (mode == "collect") e.trigger = Trigger::Collect;
        else if (mode == "finish") e.trigger = Trigger::Finish;
        else if (mode == "hazard") e.trigger = Trigger::Hazard;
        else require(mode == "none", where + ".trigger must be none, collect, finish or hazard");
    }
    e.color = text(value, "color", where);
    require(e.color.size() == 7 && e.color[0] == '#' &&
            e.color.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos,
            where + ".color must be #RRGGBB");
    return e;
}

Json encode(const Entity& e) {
    Json result = {{"id", e.id}, {"kind", e.kind}, {"position", e.position},
            {"size", e.size}, {"velocity", e.velocity}, {"color", e.color}};
    if (e.body == Body::Static) result["body"] = "static";
    if (e.body == Body::Kinematic) result["body"] = "kinematic";
    if (!e.parent.empty()) result["parent"] = e.parent;
    if (!e.texture.empty()) result["texture"] = e.texture;
    if (!e.model.empty()) result["model"] = e.model;
    if (e.rotation != Vec3{}) result["rotation"] = e.rotation;
    if (e.animation) {
        const auto& sheet = *e.animation;
        auto clip = [](Clip c) -> Json { return {{"first",c.first},{"count",c.count},{"ticks",c.ticks}}; };
        Json animation = {{"columns",sheet.columns},{"rows",sheet.rows},
                          {"idle",clip(sheet.idle)},{"faceMotion",sheet.faceMotion}};
        if (sheet.move) animation["move"] = clip(*sheet.move);
        result["animation"] = std::move(animation);
    }
    if (e.trigger == Trigger::Collect) result["trigger"] = "collect";
    if (e.trigger == Trigger::Finish) result["trigger"] = "finish";
    if (e.trigger == Trigger::Hazard) result["trigger"] = "hazard";
    return result;
}

// Lock a stable name: locking the scene itself would lose exclusion on rename.
class WriteLock {
#ifdef _WIN32
    HANDLE handle;
#else
    int fd;
#endif
public:
    explicit WriteLock(fs::path path) {
        path += ".lock";
#ifdef _WIN32
        handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            throw std::system_error(GetLastError(), std::system_category(), "open scene lock");
        OVERLAPPED offset{};
        if (!LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &offset)) {
            const auto error = GetLastError();
            CloseHandle(handle);
            throw std::system_error(error, std::system_category(), "lock scene");
        }
#else
        fd = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (fd < 0) throw std::system_error(errno, std::generic_category(), "open scene lock");
        if (::flock(fd, LOCK_EX) != 0) {
            const int error = errno;
            ::close(fd);
            throw std::system_error(error, std::generic_category(), "lock scene");
        }
#endif
    }
    WriteLock(const WriteLock&) = delete;
    WriteLock& operator=(const WriteLock&) = delete;
    ~WriteLock() {
#ifdef _WIN32
        OVERLAPPED offset{};
        UnlockFileEx(handle, 0, 1, 0, &offset);
        CloseHandle(handle);
#else
        ::close(fd);
#endif
    }
};

void publish(const fs::path& path, const std::string& bytes, bool replace) {
    auto temp = path;
#ifdef _WIN32
    temp += ".tmp." + std::to_string(GetCurrentProcessId());
    std::FILE* file = nullptr;
    const auto error = _wfopen_s(&file, temp.c_str(), L"wbx");
    if (error) throw std::system_error(error, std::generic_category(), "create temporary scene");
#else
    temp += ".tmp." + std::to_string(::getpid());
    auto* file = std::fopen(temp.c_str(), "wbx");
    if (!file) throw std::system_error(errno, std::generic_category(), "create temporary scene");
#endif
    try {
        const auto written = std::fwrite(bytes.data(), 1, bytes.size(), file);
        if (std::fclose(file) != 0 || written != bytes.size())
            throw std::runtime_error("failed writing temporary scene");
#ifdef _WIN32
        if (!MoveFileExW(temp.c_str(), path.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0))
            throw std::system_error(GetLastError(), std::system_category(), "publish scene");
#else
        if (replace) {
            fs::rename(temp, path);
        } else {
            fs::create_hard_link(temp, path);
            std::error_code ignored;
            fs::remove(temp, ignored);
        }
#endif
    } catch (...) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        throw;
    }
}
} // namespace

Json cameraJson(const CameraRig& rig) {
    return {{"position",rig.position}, {"target",rig.target},
            {"projection",rig.orthographic ? "orthographic" : "perspective"},
            {"fov",rig.fov}, {"span",rig.span},
            {"follow",rig.follow.empty() ? Json(nullptr) : Json(rig.follow)}};
}

Scene parseScene(const Json& document) {
    fields(document, "scene", {"version", "revision", "entities", "camera", "script", "audio"});
    require(integer(document, "version", "scene") == 1, "unsupported scene version");
    Scene result;
    if (document.contains("script") && !document.at("script").is_null()) {
        result.script = text(document,"script","scene");
        validateReference(result.script,"scene.script",".lua");
    }
    if (document.contains("camera")) result.camera = parseCamera(document.at("camera"));
    if (document.contains("audio")) updateCues(result.audio,document.at("audio"));
    result.revision = integer(document, "revision", "scene");
    const auto& items = field(document, "entities", "scene");
    require(items.is_array(), "scene.entities must be an array");
    std::unordered_set<std::string> ids;
    result.entities.reserve(items.size());
    for (const auto& item : items) {
        auto e = entity(item, "entities[" + std::to_string(result.entities.size()) + "]");
        require(ids.insert(e.id).second, "duplicate entity id: " + e.id);
        result.entities.push_back(std::move(e));
    }
    validateHierarchy(result);
    return result;
}

Json serialize(const Scene& scene) {
    validateHierarchy(scene);
    Json items = Json::array();
    std::unordered_set<std::string> ids;
    for (const auto& e : scene.entities) {
        require(ids.insert(e.id).second, "duplicate entity id: " + e.id);
        items.push_back(encode(e));
        entity(items.back(), "entity " + e.id);
    }
    Json result = {{"version", 1}, {"revision", scene.revision}, {"entities", std::move(items)},
                   {"camera",cameraJson(scene.camera)}};
    if (!scene.script.empty()) {
        validateReference(scene.script,"scene.script",".lua");
        result["script"] = scene.script;
    }
    for (std::size_t i = 1; i < scene.audio.size(); ++i) {
        const auto& cue = scene.audio[i];
        if (!cue.path.empty())
            result["audio"][cueNames[i]] = {{"path",cue.path},{"gain",cue.gain},{"pan",cue.pan}};
    }
    if (result.contains("audio")) {
        AudioCues checked;
        updateCues(checked,result.at("audio"));
    }
    return result;
}

Scene apply(const Scene& scene, const Json& patch) {
    fields(patch, "patch", {"revision", "ops"});
    if (integer(patch, "revision", "patch") != scene.revision)
        throw std::runtime_error("patch revision conflict");
    const auto& ops = field(patch, "ops", "patch");
    require(ops.is_array() && !ops.empty(), "patch.ops must be a nonempty array");
    if (scene.revision == std::numeric_limits<std::uint64_t>::max())
        throw std::overflow_error("scene revision exhausted");

    Scene result = scene;
    std::unordered_map<std::string, std::size_t> indices;
    auto& entities = result.entities;
    for (std::size_t i = 0; i < entities.size(); ++i) {
        const auto& e = entities[i];
        entity(encode(e), "entity " + e.id);
        require(indices.emplace(e.id, i).second, "duplicate entity id: " + e.id);
    }
    for (std::size_t i = 0; i < ops.size(); ++i) {
        const auto& op = ops[i];
        const auto where = "ops[" + std::to_string(i) + "]";
        const auto action = text(op, "op", where);
        if (action == "audio") {
            fields(op,where,{"op","changes"});
            const auto& changes = field(op,"changes",where);
            require(!changes.empty(),where + ": empty audio changes");
            updateCues(result.audio,changes);
            continue;
        }
        if (action == "script") {
            fields(op,where,{"op","path"});
            result.script = field(op,"path",where).is_null() ? "" : text(op,"path",where);
            if (!result.script.empty()) validateReference(result.script,where+".path",".lua");
            result.scriptSource.reset();
            continue;
        }
        if (action == "camera") {
            fields(op, where, {"op","changes"});
            const auto& changes = field(op, "changes", where);
            require(changes.is_object() && !changes.empty(), where + ": expected camera changes");
            auto merged = cameraJson(result.camera);
            merged.update(changes);
            result.camera = parseCamera(merged);
            continue;
        }
        if (action == "add") {
            fields(op, where, {"op", "entity"});
            auto e = entity(field(op, "entity", where), where + ".entity");
            require(indices.emplace(e.id, entities.size()).second, where + ": duplicate id " + e.id);
            entities.push_back(std::move(e));
            continue;
        }
        require(action == "remove" || action == "set", where + ": unknown operation " + action);
        const auto id = text(op, "id", where);
        const auto it = indices.find(id);
        require(it != indices.end(), where + ": unknown entity " + id);
        auto& target = entities[it->second];
        if (action == "remove") {
            fields(op, where, {"op", "id"});
            target.id.clear(); // Tombstone; compact once to preserve order.
            indices.erase(it);
        } else {
            fields(op, where, {"op", "id", "changes"});
            const auto& changes = field(op, "changes", where);
            fields(changes, where + ".changes", {"kind", "position", "size", "velocity", "color", "body", "parent", "trigger", "texture", "model", "animation", "rotation"});
            require(!changes.empty(), where + ".changes must not be empty");
            auto updated = encode(target);
            updated.update(changes);
            target = entity(updated, where + ".changes");
        }
    }
    std::erase_if(entities, [](const Entity& e) { return e.id.empty(); });
    validateHierarchy(result);
    ++result.revision;
    return result;
}

Json readDocument(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open document: " + path.string());
    input.exceptions(std::ios::badbit);
    std::vector<std::unordered_set<std::string>> keys;
    auto uniqueKeys = [&](int, Json::parse_event_t event, Json& value) {
        if (event == Json::parse_event_t::object_start) keys.emplace_back();
        if (event == Json::parse_event_t::object_end) keys.pop_back();
        if (event == Json::parse_event_t::key) {
            const auto& key = value.get_ref<const std::string&>();
            require(keys.back().insert(key).second, "duplicate JSON key: " + key);
        }
        return true;
    };
    return Json::parse(input, uniqueKeys);
}

void createDocument(const fs::path& path, const Json& document) {
    require(path.has_filename(), "missing document filename");
    if (fs::exists(path)) throw std::runtime_error("document already exists: " + path.string());
    publish(path, document.dump(2) + "\n", false);
}

Scene load(const fs::path& path) {
    auto scene = parseScene(readDocument(path));
    loadScript(scene,path);
    return scene;
}

void save(const fs::path& path, const Scene& scene, std::optional<std::uint64_t> expected,
          std::string_view expectedContent) {
    require(path.has_filename(), "missing scene filename");
    if (expected) require(scene.revision > *expected, "new scene revision must advance");
    const auto bytes = serialize(scene).dump(2) + "\n";
    WriteLock lock(path);
    if (expected) {
        const auto disk = parseScene(readDocument(path));
        if (disk.revision != *expected) throw std::runtime_error("save revision conflict");
        if (!expectedContent.empty() && serialize(disk).dump() != expectedContent)
            throw std::runtime_error("save content conflict: scene changed outside the editor");
    } else if (fs::exists(path)) {
        throw std::runtime_error("scene already exists");
    }
    publish(path, bytes, expected.has_value());
}

} // namespace haniya
