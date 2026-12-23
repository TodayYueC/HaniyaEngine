#pragma once
// The files of a project that hold scenes, as JSON that keeps its order, and the helpers to change them.
#include <haniya/operations/SceneEditor.hpp>
#include <nlohmann/json.hpp>
#include <functional>
#include <map>

namespace haniya::operations {
using Json = nlohmann::ordered_json;
using Bytes = std::vector<std::uint8_t>;

struct SceneEditor::State {
    Json project, scene;
    std::string scenePath;                                          // "Scenes/<id>.json"
    std::map<std::string, std::shared_ptr<const Bytes>> files{};    // Models that detaching made, by path.
};

// One line for what fits on one, so that a changed value is a changed line.
std::string pretty(const Json&);
Json valueJson(const schema::Value&);                       // {"type": "vec3", "value": [0, 1, 0]}
schema::Value valueFrom(const Json&, const std::string& where);  // Of a request: a bare value; throws Error.

[[noreturn]] inline void fail(ErrorCode code, std::string where, std::string why) { throw Error{code, std::move(where), std::move(why)}; }
template<class T> T take(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw *error;
    return std::get<T>(std::move(result));
}
inline void take(const Status& status) { if (status) throw *status; }

// Reading and changing the scene document. Members are named by the id of their object and "house/roof".
class SceneText {
public:
    explicit SceneText(SceneEditor::State& state) : state_(state) {}

    Json* object(const std::string& id);
    Json& objects() { return state_.scene["objects"]; }
    Json& edits();
    Json& extractions();
    static bool names(const Json& entry, const std::string& id, const std::string& member);       // This one.
    static bool under(const Json& entry, const std::string& id, const std::string& member);       // It or something below it.
    static std::string memberOf(const Json& entry);
    static Json segments(const std::string& member);

    void edit(const std::string& id, const std::string& member, const std::string& field, const schema::Value& base, const schema::Value& edited);
    std::string assetOfContent(const std::string& content, const std::string& member);
    std::string assetOfPath(const std::string& path, const std::string& member);
    void dropUnusedAssets();
    std::string freeId(const std::string& name);
    std::string freeName(const std::string& wanted);
    // {"id", "name", "parent", "components"} with a transform; `asset` may be empty.
    Json& addObject(const std::string& id, const std::string& name, const Json& parent, const world::Transform&, const std::string& asset);
    static void place(Json& object, const world::Transform&);
    // A field of the object itself, in its components.
    static void setOwn(Json& object, const std::string& field, const schema::Value&);
    // The object and everything that hangs on it in the scene.
    std::vector<std::string> family(const std::string& id);
    void erase(const std::string& id);  // With its family.

private:
    std::string asset(Json entry);
    SceneEditor::State& state_;
};
}
