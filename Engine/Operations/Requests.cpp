// The operations as JSON, for commands and other programs.
#include "Editor.hpp"
#include <algorithm>

namespace haniya::operations {
namespace {
using runtime::Session;

// A request with its fields, each of which has to be known.
class Request {
public:
    Request(const Json& json, std::initializer_list<const char*> known) : json_(json) {
        for (const auto& [key, _] : json.items())
            if (key != "op" && std::none_of(known.begin(), known.end(), [&](const char* k) { return key == k; })) {
                std::string all;
                for (const auto* k : known) all += (all.empty() ? "" : ", ") + std::string(k);
                fail(ErrorCode::InvalidValue, op() + "." + key, all.empty() ? "takes no fields" : "is not one of its fields, which are " + all);
            }
    }
    std::string op() const { return json_.at("op").get<std::string>(); }
    bool has(const char* key) const { return json_.contains(key); }
    std::string text(const char* key, bool needed = false) const {
        if (!has(key)) {
            if (needed) fail(ErrorCode::MissingInput, op() + "." + key, "is missing");
            return {};
        }
        if (!json_.at(key).is_string()) fail(ErrorCode::InvalidValue, op() + "." + key, "expected text");
        return json_.at(key).get<std::string>();
    }
    bool flag(const char* key) const {
        if (!has(key)) return false;
        if (!json_.at(key).is_boolean()) fail(ErrorCode::InvalidValue, op() + "." + key, "expected true or false");
        return json_.at(key).get<bool>();
    }
    Target target() const { return {text("object", true), text("member")}; }
    std::optional<world::Transform> place() const {
        if (!has("translation") && !has("rotation") && !has("scale")) return {};
        world::Transform out;
        out.position = vec("translation", out.position), out.scale = vec("scale", out.scale);
        if (has("rotation")) {
            const auto v = valueFrom(json_.at("rotation"), op() + ".rotation");
            const auto* q = std::get_if<schema::Vec4>(&v);
            if (q) out.rotation = {float((*q)[0]), float((*q)[1]), float((*q)[2]), float((*q)[3])};
            if (!q || !out.valid()) fail(ErrorCode::InvalidValue, op() + ".rotation", "expected a unit quaternion");
        }
        return out;
    }
    const Json& operator[](const char* key) const {
        if (!has(key)) fail(ErrorCode::MissingInput, op() + "." + key, "is missing");
        return json_.at(key);
    }

private:
    base::Vec3 vec(const char* key, base::Vec3 fallback) const {
        if (!has(key)) return fallback;
        const auto v = valueFrom(json_.at(key), op() + "." + key);
        const auto* three = std::get_if<schema::Vec3>(&v);
        if (!three) fail(ErrorCode::InvalidValue, op() + "." + key, "expected 3 numbers");
        return {float((*three)[0]), float((*three)[1]), float((*three)[2])};
    }
    const Json& json_;
};

// Numbers with the digits of the floats they were.
void tidy(Json& json) {
    if (json.is_structured()) for (auto& each : json) tidy(each);
    if (json.is_number_float() && double(float(json.get<double>())) == json.get<double>()) json = Json::parse(pretty(json));
}

Json lossesJson(const std::vector<content::Loss>& losses) {
    Json out = Json::array();
    for (const auto& loss : losses) out.push_back({{"where", loss.where}, {"what", loss.what}});
    return out;
}
Json bare(const std::optional<schema::Value>& v) { return v ? valueJson(*v).at("value") : Json(); }

// Every change by hand, and what the code says there now.
Json changes(Session& session) {
    Json list = Json::array(), detached = Json::array();
    for (const auto& e : session.edits()) {
        static constexpr const char* states[]{"applied", "codeChanged", "gone"};
        Json row{{"object", e.name}, {"member", e.member}, {"field", e.field}, {"value", bare(e.edited)}, {"was", bare(e.base)}, {"code", bare(e.code)},
                 {"state", states[std::size_t(e.state)]}, {"source", session.host().source(e.location)}};
        if (!e.why.empty()) row["why"] = e.why;
        list.push_back(std::move(row));
    }
    if (const auto& scene = session.scene())
        for (const auto& [key, object] : scene->extracted) {
            const auto from = session.thing(key.first.text()), to = session.thing(object.text());
            const auto name = [](const auto& thing) { return std::holds_alternative<runtime::PlacedThing>(thing) ? std::get<runtime::PlacedThing>(thing).name : std::string{}; };
            const auto shows = std::holds_alternative<runtime::PlacedThing>(to) ? std::get<runtime::PlacedThing>(to).content : std::string{};
            detached.push_back({{"object", name(from)}, {"member", key.second}, {"now", name(to)}, {"file", shows.starts_with("file:") ? shows.substr(5) : shows}});
        }
    return {{"changes", std::move(list)}, {"detached", std::move(detached)}};
}

Json objects(Session& session, const Request& request) {
    const auto only = request.text("object"), below = request.text("member");
    Json out = Json::array();
    const auto wanted = only.empty() ? std::string{} : take(session.thing(only)).id.text();
    for (const auto& thing : take(session.placed())) {
        if (!wanted.empty() && thing.id.text() != wanted) continue;
        Json row{{"object", thing.name}, {"id", thing.id.text()}};
        if (!thing.content.empty()) row["shows"] = thing.content;
        if (!thing.only.empty()) row["only"] = thing.only;
        if (thing.automatic) row["automatic"] = true;
        auto& members = row["members"] = Json::array();
        for (const auto& m : thing.members) {
            if (!below.empty() && m.name != below && !m.name.starts_with(below + "/")) continue;
            Json item{{"member", m.name}, {"translation", {m.local.position.x, m.local.position.y, m.local.position.z}}};
            if (m.local.rotation != base::Quat{}) item["rotation"] = {m.local.rotation.x, m.local.rotation.y, m.local.rotation.z, m.local.rotation.w};
            if (m.local.scale != base::Vec3{1, 1, 1}) item["scale"] = {m.local.scale.x, m.local.scale.y, m.local.scale.z};
            if (!m.moves) item["moves"] = false;
            for (const auto& [name, has] : {std::pair{"mesh", m.mesh}, std::pair{"light", m.light}, std::pair{"camera", m.lens}, std::pair{"hidden", !m.visible}}) if (has) item[name] = true;
            if (!m.components.empty()) item["components"] = m.components;
            if (!m.location.empty()) item["source"] = session.host().source(m.location);
            members.push_back(std::move(item));
        }
        out.push_back(std::move(row));
    }
    return {{"objects", std::move(out)}};
}
}  // namespace

Result<std::string> SceneEditor::run(Session& session, std::string_view text) {
    Json answer = Json::object();
    const auto error = guarded([&] {
        Json json;
        try {
            json = Json::parse(text);
        } catch (const Json::exception& e) {
            fail(ErrorCode::Corrupt, "request", std::string("invalid JSON: ") + e.what());
        }
        if (!json.is_object() || !json.contains("op") || !json["op"].is_string()) fail(ErrorCode::MissingInput, "op", "a request is an object with an op");
        const auto op = json["op"].get<std::string>();
        answer["op"] = op;
        if (op == "set") {
            const Request r(json, {"object", "member", "values"});
            if (!r["values"].is_object() || r["values"].empty()) fail(ErrorCode::InvalidValue, "set.values", "expected an object with the fields to change");
            std::vector<Change> list;
            for (const auto& [field, value] : r["values"].items()) list.push_back({r.target(), field, valueFrom(value, "set.values." + field)});
            take(set(session, std::move(list)));
        } else if (op == "delete") {
            const Request r(json, {"object", "member"});
            take(erase(session, {r.target()}));
        } else if (op == "copy") {
            const Request r(json, {"object", "member", "name", "translation", "rotation", "scale"});
            const auto id = take(copy(session, r.target(), r.text("name"), r.place()));
            answer["object"] = take(session.thing(id)).name, answer["id"] = id;
        } else if (op == "detach") {
            const Request r(json, {"object", "member", "file"});
            const auto made = take(detach(session, r.target(), r.text("file")));
            answer["object"] = take(session.thing(made.object)).name, answer["id"] = made.object, answer["file"] = made.file, answer["losses"] = lossesJson(made.losses);
        } else if (op == "revert") {
            const Request r(json, {"object", "member", "field"});
            take(revert(session, r.target(), r.text("field")));
        } else if (op == "keep") {
            const Request r(json, {"object", "member", "field", "pin"});
            take(keep(session, r.target(), r.text("field", true), r.flag("pin")));
        } else if (op == "add") {
            const Request r(json, {"shows", "name", "parent", "translation", "rotation", "scale", "components"});
            const auto id = take(add(session, {r.text("shows"), r.text("name"), r.place().value_or(world::Transform{}), r.text("parent"), r.has("components") ? r["components"].dump() : std::string{}}));
            answer["object"] = take(session.thing(id)).name, answer["id"] = id;
        } else if (op == "addScene") {
            const Request r(json, {"name"});
            take(addScene(session, r.text("name", true)));
        } else if (op == "scenes") {
            const Request r(json, {});
            auto& list = answer["scenes"] = Json::array();
            const auto& project = impl_->now->project;
            const auto start = project.value("startScene", project.at("scenes")[0].at("id").get<std::string>());
            for (const auto& s : session.manifest().scenes) {
                Json row{{"name", s.name}, {"path", s.path}};
                if (s.id.text() == start) row["start"] = true;
                if (s.path == impl_->now->scenePath) row["edited"] = true;
                list.push_back(std::move(row));
            }
        } else if (op == "rename") {
            const Request r(json, {"object", "name"});
            take(rename(session, r.target(), r.text("name", true)));
        } else if (op == "undo" || op == "redo") {
            const Request r(json, {});
            if (op == "undo" ? !canUndo() : !canRedo()) fail(ErrorCode::MissingInput, op, "there is nothing to " + op);
            take(op == "undo" ? undo(session) : redo(session));
        } else if (op == "list") {
            const Request r(json, {});
            answer.update(changes(session));
        } else if (op == "objects") {
            answer.update(objects(session, Request(json, {"object", "member"})));
        } else if (op == "export") {
            const Request r(json, {"object", "member", "file"});
            const auto file = r.text("file", true);
            answer["file"] = file;
            answer["losses"] = lossesJson(take(exportGlb(session, r.target(), std::filesystem::path(std::u8string(file.begin(), file.end())))));
        } else {
            fail(ErrorCode::Unsupported, "op", "\"" + op + "\" is not one of set, delete, copy, detach, revert, keep, add, addScene, scenes, rename, undo, redo, list, objects and export");
        }
    });
    if (error) return *error;
    tidy(answer);
    return answer.dump();
}
}
