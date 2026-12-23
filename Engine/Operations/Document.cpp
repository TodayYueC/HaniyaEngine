#include "Document.hpp"
#include <haniya/base/Sha256.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <set>

namespace haniya::operations {
namespace {
std::string number(const Json& v) {
    if (!v.is_number_float()) return v.dump();
    // What came from the engine has the digits of a float, not those of the double that holds it.
    const auto value = v.get<double>();
    if (double(float(value)) != value) return v.dump();
    char text[32];
    const auto end = std::to_chars(text, text + sizeof text, float(value)).ptr;
    return {text, end};
}
void write(std::string& out, const Json& v, std::size_t indent) {
    if (!v.is_structured()) {
        out += v.is_number() ? number(v) : v.dump();
        return;
    }
    const bool object = v.is_object();
    const auto each = [&](const auto& between) {
        bool first = true;
        for (const auto& item : v.items()) {
            between(first);
            first = false;
            if (object) out += Json(item.key()).dump() + ": ";
            write(out, item.value(), indent + 2);
        }
    };
    const auto start = out.size();
    out += object ? '{' : '[';
    each([&](bool first) { if (!first) out += ", "; });
    out += object ? '}' : ']';
    if (out.size() - start + indent <= 140 && out.find('\n', start) == out.npos) return;
    out.resize(start);
    out += object ? '{' : '[';
    each([&](bool first) { out += (first ? "\n" : ",\n") + std::string(indent + 2, ' '); });
    out += "\n" + std::string(indent, ' ') + (object ? '}' : ']');
}
std::array<double, 4> unit(const base::Quat& q) {
    std::array<double, 4> out{q.x, q.y, q.z, q.w};
    const double n = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
    for (auto& v : out) v /= n;
    return out;
}
std::string hexId(const std::string& of) { return base::sha256("haniya " + of).substr(0, 32); }
}  // namespace

std::string pretty(const Json& json) {
    std::string out;
    write(out, json, 0);
    return out + "\n";
}

Json valueJson(const schema::Value& value) {
    static constexpr const char* kinds[]{"bool", "number", "string", "vec2", "vec3", "vec4", "asset"};
    return std::visit([&](const auto& v) -> Json {
        Json data;
        if constexpr (std::is_same_v<std::decay_t<decltype(v)>, std::optional<base::AssetId>>) data = v ? Json(v->text()) : Json();
        else data = v;
        return {{"type", kinds[value.index()]}, {"value", std::move(data)}};
    }, value);
}

schema::Value valueFrom(const Json& j, const std::string& where) {
    if (j.is_boolean()) return j.get<bool>();
    if (j.is_number()) return j.get<double>();
    if (j.is_string()) return j.get<std::string>();
    if (j.is_array() && std::all_of(j.begin(), j.end(), [](const Json& n) { return n.is_number(); })) {
        if (j.size() == 2) return j.get<schema::Vec2>();
        if (j.size() == 3) return j.get<schema::Vec3>();
        if (j.size() == 4) return j.get<schema::Vec4>();
    }
    fail(ErrorCode::InvalidValue, where, "expected true or false, a number, text or 2 to 4 numbers");
}

Json* SceneText::object(const std::string& id) {
    for (auto& o : objects()) if (o.at("id") == id) return &o;
    return nullptr;
}

Json& SceneText::edits() {
    auto& scene = state_.scene;
    if (!scene.contains("overrides")) scene["overrides"] = {{"version", 1}, {"edits", Json::array()}, {"extractions", Json::array()}};
    return scene["overrides"]["edits"];
}
Json& SceneText::extractions() { return edits(), state_.scene["overrides"]["extractions"]; }

std::string SceneText::memberOf(const Json& entry) {
    std::string out;
    for (const auto& s : entry.at("segments")) out += (out.empty() ? "" : "/") + s.get<std::string>();
    return out;
}
Json SceneText::segments(const std::string& member) {
    Json out = Json::array();
    for (std::size_t at = 0; at <= member.size();) {
        const auto end = std::min(member.find('/', at), member.size());
        out.push_back(member.substr(at, end - at));
        at = end + 1;
    }
    return out;
}
bool SceneText::names(const Json& entry, const std::string& id, const std::string& member) { return entry.at("generator") == id && memberOf(entry) == member; }
bool SceneText::under(const Json& entry, const std::string& id, const std::string& member) {
    if (entry.at("generator") != id) return false;
    const auto at = memberOf(entry);
    return member.empty() || at == member || at.starts_with(member + "/");
}

void SceneText::edit(const std::string& id, const std::string& member, const std::string& field, const schema::Value& base, const schema::Value& edited) {
    auto& all = edits();
    const auto same = std::find_if(all.begin(), all.end(), [&](const Json& e) { return names(e, id, member) && e.at("field") == field; });
    if (runtime::sameValue(base, edited)) {  // Back to what the code says.
        if (same != all.end()) all.erase(same);
        return;
    }
    Json entry{{"generator", id}, {"segments", segments(member)}, {"field", field}, {"base", valueJson(base)}, {"edited", valueJson(edited)}, {"pinned", false}};
    if (same != all.end()) *same = std::move(entry);
    else all.push_back(std::move(entry));
}

std::string SceneText::asset(Json entry) {
    auto& all = state_.project["assets"];
    if (all.is_null()) all = Json::array();
    for (const auto& a : all) {
        auto rest = a;
        rest.erase("id");
        if (rest == entry) return a.at("id").get<std::string>();
    }
    const auto id = hexId("asset " + state_.project.at("id").get<std::string>() + entry.dump());
    Json made{{"id", id}};
    made.update(entry);
    all.push_back(std::move(made));
    return id;
}
std::string SceneText::assetOfContent(const std::string& content, const std::string& member) {
    // Content of a file goes by the file.
    if (content.starts_with("file:")) return assetOfPath(content.substr(5), member);
    Json entry{{"content", content}};
    if (!member.empty()) entry["member"] = member;
    return asset(std::move(entry));
}
std::string SceneText::assetOfPath(const std::string& path, const std::string& member) {
    Json entry{{"path", path}};
    if (!member.empty()) entry["member"] = member;
    return asset(std::move(entry));
}
void SceneText::dropUnusedAssets() {
    if (!state_.project.contains("assets") || state_.project.at("scenes").size() > 1) return;  // Another scene may use them.
    const auto text = state_.scene.dump();
    auto& all = state_.project["assets"];
    for (auto it = all.begin(); it != all.end();) {
        const auto path = it->value("path", "");
        const bool ours = it->contains("content") || state_.files.contains(path);
        if (ours && text.find(it->at("id").get<std::string>()) == text.npos) {
            state_.files.erase(path);
            it = all.erase(it);
        } else ++it;
    }
}

std::string SceneText::freeId(const std::string& name) {
    for (int n = 0;; ++n) {
        auto id = hexId("object " + state_.scene.at("sceneId").get<std::string>() + "/" + name + (n ? "#" + std::to_string(n) : ""));
        if (!object(id)) return id;
    }
}
std::string SceneText::freeName(const std::string& wanted) {
    const auto taken = [&](const std::string& name) { return std::any_of(objects().begin(), objects().end(), [&](const Json& o) { return o.at("name") == name; }); };
    if (!taken(wanted)) return wanted;
    const auto last = wanted.find_last_not_of("0123456789");
    const auto stem = last == wanted.npos || last + 1 == wanted.size() ? wanted + " " : wanted.substr(0, last + 1);
    for (int n = 2;; ++n) if (const auto name = stem + std::to_string(n); !taken(name)) return name;
}

Json& SceneText::addObject(const std::string& id, const std::string& name, const Json& parent, const world::Transform& at, const std::string& asset) {
    Json object{{"id", id}, {"name", name}, {"parent", parent}, {"components", {{"engine.Transform3D", {{"version", 1}, {"data", Json::object()}}}}}};
    if (const auto* over = parent.is_string() ? this->object(parent.get<std::string>()) : nullptr; over && over->at("components").contains("engine.Transform2D"))
        object["components"] = {{"engine.Transform2D", {{"version", 1}, {"data", Json::object()}}}};
    place(object, at);
    if (!asset.empty()) object["components"]["engine.Visual"] = {{"version", 1}, {"data", {{"asset", asset}, {"visible", true}}}};
    objects().push_back(std::move(object));
    return objects().back();
}

void SceneText::place(Json& object, const world::Transform& t) {
    auto& components = object["components"];
    if (components.contains("engine.Transform2D")) {
        auto& data = components["engine.Transform2D"]["data"];
        data["translation"] = {t.position.x, -t.position.y};
        data["rotation"] = float(-2 * std::atan2(t.rotation.z, t.rotation.w));
        data["scale"] = {t.scale.x, t.scale.y};
        return;
    }
    auto& data = components["engine.Transform3D"]["data"];
    data["translation"] = {t.position.x, t.position.y, t.position.z};
    data["rotation"] = unit(t.rotation);
    data["scale"] = {t.scale.x, t.scale.y, t.scale.z};
}

void SceneText::setOwn(Json& object, const std::string& field, const schema::Value& value) {
    auto& components = object["components"];
    const auto name = object.at("name").get<std::string>();
    const auto raw = valueJson(value).at("value");
    if (field == "visible") {
        if (!components.contains("engine.Visual")) components["engine.Visual"] = {{"version", 1}, {"data", {{"asset", nullptr}}}};
        components["engine.Visual"]["data"]["visible"] = raw;
        return;
    }
    if (field == "translation" || field == "rotation" || field == "scale") {
        const bool flat = components.contains("engine.Transform2D");
        auto& data = components[flat ? "engine.Transform2D" : "engine.Transform3D"]["data"];
        if (!flat) {
            if (raw.size() != (field == "rotation" ? 4u : 3u)) fail(ErrorCode::InvalidValue, name + "." + field, field == "rotation" ? "expected a unit quaternion" : "expected 3 numbers");
            data[field] = raw;
            if (field == "rotation") {
                const auto& q = std::get<schema::Vec4>(value);
                data[field] = unit({float(q[0]), float(q[1]), float(q[2]), float(q[3])});
            }
            return;
        }
        // In pixels from the top left and clockwise, as the file has it.
        if (field == "rotation" ? !raw.is_number() : raw.size() != 2) fail(ErrorCode::InvalidValue, name + "." + field, field == "rotation" ? "a 2D object turns by one angle, clockwise in radians" : "expected 2 numbers");
        data[field] = raw;
        return;
    }
    for (const auto& [prefix, component] : {std::pair{std::string("component:core.Light"), "engine.Light"}, std::pair{std::string("component:core.Lens"), "engine.Camera"}}) {
        if (!field.starts_with(prefix)) continue;
        if (field == prefix) {
            if (!raw.is_boolean()) fail(ErrorCode::InvalidValue, name + "." + field, "expected true or false");
            if (!raw.get<bool>()) components.erase(component);
            else if (!components.contains(component)) components[component] = {{"version", 1}, {"data", Json::object()}};
            return;
        }
        if (!components.contains(component)) fail(ErrorCode::MissingComponent, name + "." + field, "it has none; set " + prefix + " to true first");
        const auto key = field.substr(prefix.size() + 1);
        components[component]["data"][key == "fovY" ? "fov" : key] = raw;
        return;
    }
    fail(ErrorCode::Unsupported, name + "." + field, "an object of the scene file has translation, rotation, scale, visible, component:core.Light and component:core.Lens; name a member to change what it shows");
}

std::vector<std::string> SceneText::family(const std::string& id) {
    std::vector<std::string> out{id};
    for (std::size_t i = 0; i < out.size(); ++i)
        for (const auto& o : objects()) if (o.at("parent") == out[i]) out.push_back(o.at("id").get<std::string>());
    return out;
}

void SceneText::erase(const std::string& id) {
    for (const auto& each : family(id)) {
        auto& all = objects();
        all.erase(std::find_if(all.begin(), all.end(), [&](const Json& o) { return o.at("id") == each; }));
        auto& changes = edits();
        for (auto it = changes.begin(); it != changes.end();) it = it->at("generator") == each ? changes.erase(it) : it + 1;
        auto& taken = extractions();
        for (auto it = taken.begin(); it != taken.end();) {
            if (it->at("generator") == each) it = taken.erase(it);
            else if (it->at("object") == each) {
                // It came from the code, which must not bring it back.
                const auto from = it->at("generator").get<std::string>(), member = memberOf(*it);
                it = taken.erase(it);
                edit(from, member, "deleted", false, true);
            } else ++it;
        }
    }
    dropUnusedAssets();
}
}
