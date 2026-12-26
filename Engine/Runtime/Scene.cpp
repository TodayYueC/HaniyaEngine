#include <haniya/runtime/Scene.hpp>
#include <haniya/base/Digest.hpp>
#include <haniya/base/Sha256.hpp>
#include <haniya/content/Codec.hpp>
#include <haniya/runtime/Session.hpp>
#include <haniya/schema/Registry.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <tuple>

namespace haniya::runtime {
namespace {
using Json = nlohmann::json;
using schema::Value;
using schema::Values;

// Thrown inside parseScene only: a document has far more places to be wrong than it has uses.
struct Wrong {
    std::string where, what;
    ErrorCode code = ErrorCode::InvalidValue;
};
const Json& need(const Json& j, const char* key, const std::string& where) {
    if (!j.is_object() || !j.contains(key)) throw Wrong{where, std::string("missing ") + key, ErrorCode::MissingInput};
    return j.at(key);
}
template<class Id> Id idOf(const Json& j, const std::string& where) {
    if (j.is_string())
        if (auto id = Id::decode(j.get<std::string>())) return *id;
    throw Wrong{where, "expected nonzero 32-digit lowercase hex ID", ErrorCode::InvalidId};
}
template<std::size_t N> std::array<double, N> numbers(const Json& j, const std::string& where) {
    if (!j.is_array() || j.size() != N || !std::all_of(j.begin(), j.end(), [](const Json& n) { return n.is_number(); }))
        throw Wrong{where, "expected " + std::to_string(N) + " numbers"};
    return j.get<std::array<double, N>>();
}
Value valueLike(const Value& initial, const Json& j, const std::string& where) {
    return std::visit([&](const auto& v) -> Value {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, bool>) {
            if (j.is_boolean()) return j.get<bool>();
            throw Wrong{where, "expected true or false"};
        } else if constexpr (std::is_same_v<T, double>) {
            if (j.is_number()) return j.get<double>();
            throw Wrong{where, "expected a number"};
        } else if constexpr (std::is_same_v<T, std::string>) {
            if (j.is_string()) return j.get<std::string>();
            throw Wrong{where, "expected text"};
        } else if constexpr (std::is_same_v<T, std::optional<AssetId>>) {
            if (j.is_null()) return T{};
            return T{idOf<AssetId>(j, where)};
        } else {
            return numbers<std::tuple_size_v<T>>(j, where);
        }
    }, initial);
}

Values component(const schema::Registry& registry, const std::string& key, const Json& record, const std::string& where) {
    const auto* type = registry.find(key);
    const auto at = where + " " + key;
    if (!type) throw Wrong{at, "the runtime does not know this component; add components of the game from TypeScript, with ctx.sceneObject", ErrorCode::Unsupported};
    const auto& version = need(record, "version", at);
    if (!version.is_number_unsigned() || version.get<std::uint64_t>() != type->version)
        throw Wrong{at, "version " + version.dump() + " is not supported; this engine reads version " + std::to_string(type->version), ErrorCode::Unsupported};
    const auto& data = need(record, "data", at);
    if (!data.is_object()) throw Wrong{at, "data must be an object"};
    Values values;
    for (const auto& [name, raw] : data.items()) {
        const auto field = std::find_if(type->fields.begin(), type->fields.end(), [&](const auto& f) { return f.name == name; });
        if (field == type->fields.end()) throw Wrong{at + "." + name, "unknown field"};
        values[name] = valueLike(field->initial, raw, at + "." + name);
    }
    try {
        return registry.resolve(key, type->version, values);
    } catch (const std::invalid_argument&) {
        throw Wrong{at, "a value is out of range or a rotation is not a unit quaternion", ErrorCode::OutOfRange};
    }
}

template<class T> const T& get(const Values& values, const char* name) { return std::get<T>(values.at(name)); }
float number(const Values& values, const char* name) { return float(get<double>(values, name)); }
world::Vec3 vec(const schema::Vec3& v) { return {float(v[0]), float(v[1]), float(v[2])}; }
base::Quat unit(const std::array<double, 4>& q) {
    const auto n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    return {float(q[0] / n), float(q[1] / n), float(q[2] / n), float(q[3] / n)};
}

world::Transform placed(const Values& v, bool flat) {
    if (!flat) return {vec(get<schema::Vec3>(v, "translation")), unit(get<schema::Vec4>(v, "rotation")), vec(get<schema::Vec3>(v, "scale"))};
    const auto& p = get<schema::Vec2>(v, "translation");
    const auto& s = get<schema::Vec2>(v, "scale");
    const auto half = -get<double>(v, "rotation") / 2;  // Clockwise, because y is down in the file.
    return {{float(p[0]), float(-p[1]), 0}, {0, 0, float(std::sin(half)), float(std::cos(half))}, {float(s[0]), float(s[1]), 1}};
}
render::Lens lensOf(const Values& v) {
    render::Lens lens;
    lens.orthographic = get<bool>(v, "orthographic");
    lens.fovY = number(v, "fov");
    lens.height = number(v, "height");
    lens.nearPlane = number(v, "near");
    lens.farPlane = number(v, "far");
    lens.order = std::int32_t(get<double>(v, "order"));
    return lens;
}
render::Light lightOf(const Values& v, const std::string& where) {
    render::Light light;
    const auto& kind = get<std::string>(v, "kind");
    if (kind == "directional") light.kind = render::LightKind::Directional;
    else if (kind == "point") light.kind = render::LightKind::Point;
    else if (kind == "spot") light.kind = render::LightKind::Spot;
    else throw Wrong{where + " engine.Light.kind", "expected directional, point or spot"};
    light.color = vec(get<schema::Vec3>(v, "color"));
    light.intensity = number(v, "intensity");
    light.range = number(v, "range");
    light.inner = number(v, "inner");
    light.outer = number(v, "outer");
    light.castShadows = get<bool>(v, "castShadows");
    light.natural = get<bool>(v, "natural");
    light.radius = number(v, "radius");
    return light;
}

SceneObject objectOf(const schema::Registry& registry, const Json& j, const std::string& where) {
    SceneObject out{idOf<ObjectId>(need(j, "id", where), where + " id")};
    if (const auto& name = need(j, "name", where); name.is_string()) out.name = name.get<std::string>();
    else throw Wrong{where, "name must be text"};
    if (const auto& parent = need(j, "parent", where); !parent.is_null()) out.parent = idOf<ObjectId>(parent, where + " parent");
    const auto& components = need(j, "components", where);
    if (!components.is_object()) throw Wrong{where, "components must be an object"};
    out.flat = components.contains("engine.Transform2D");
    if (out.flat == components.contains("engine.Transform3D")) throw Wrong{where, "needs one of engine.Transform2D and engine.Transform3D"};
    for (const auto& [key, record] : components.items()) {
        const auto values = component(registry, key, record, where);
        if (key == "engine.Transform2D" || key == "engine.Transform3D") out.local = placed(values, out.flat);
        else if (key == "engine.Visual") {
            out.asset = get<std::optional<AssetId>>(values, "asset");
            out.visible = get<bool>(values, "visible");
        } else if (key == "engine.Camera") {
            out.camera = lensOf(values);
            if (auto error = render::validate(*out.camera)) throw Wrong{where + " engine.Camera", error->message, error->code};
        } else if (key == "engine.Light") {
            out.light = lightOf(values, where);
            if (auto error = render::validate(*out.light)) throw Wrong{where + " engine.Light", error->message, error->code};
        }
    }
    return out;
}

MemberKey memberOf(const Json& j, const std::string& where) {
    std::string name;
    const auto& segments = need(j, "segments", where);
    if (!segments.is_array() || segments.empty()) throw Wrong{where, "segments must name a member"};
    for (const auto& s : segments) {
        if (!s.is_string() || s.get<std::string>().empty()) throw Wrong{where, "segments must be texts"};
        name += (name.empty() ? "" : "/") + s.get<std::string>();
    }
    return {idOf<ObjectId>(need(j, "generator", where), where + " generator"), name};
}
// The kind of value a field holds; none for fields of components, which hold what the component says.
std::optional<Value> kindOf(const std::string& field, const std::string& where) {
    if (field == "visible" || field == "deleted") return false;
    if (field == "translation" || field == "scale") return schema::Vec3{};
    if (field == "rotation" || field == "tint") return schema::Vec4{};
    const auto slot = field.starts_with("material/") ? field.substr(9) : std::string{};
    if (field == "material" || (!slot.empty() && slot.size() < 6 && slot.find_first_not_of("0123456789") == slot.npos)) return std::string{};
    if (field.starts_with("component:") && field.size() > 10) return {};
    throw Wrong{where, "the runtime applies translation, rotation, scale, tint, visible, deleted, material, material/<slot>, component:<name> and component:<name>/<field>, not " + field, ErrorCode::Unsupported};
}
Value editValue(const std::optional<Value>& kind, const std::string& field, const Json& j, const std::string& where) {
    static const std::vector<std::pair<std::string, Value>> types{{"bool", false}, {"number", 0.}, {"string", std::string{}}, {"vec2", schema::Vec2{}}, {"vec3", schema::Vec3{}}, {"vec4", schema::Vec4{}}};
    const auto& type = need(j, "type", where);
    const auto it = std::find_if(types.begin(), types.end(), [&](const auto& t) { return type == t.first; });
    if (it == types.end() || (kind && kind->index() != it->second.index())) throw Wrong{where + ".type", "is not a type this field can have"};
    auto out = valueLike(it->second, need(j, "value", where), where);
    if (field == "rotation") {
        const auto& q = std::get<schema::Vec4>(out);
        if (!(std::abs(std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]) - 1) < 1e-4)) throw Wrong{where, "expected a unit quaternion"};
    }
    return out;
}

// Parents before children, everything else in the order of the file.
std::vector<SceneObject> ordered(std::vector<SceneObject> objects) {
    std::map<ObjectId, std::size_t> index;
    for (std::size_t i = 0; i < objects.size(); ++i)
        if (!index.emplace(objects[i].id, i).second) throw Wrong{"object \"" + objects[i].name + "\"", "its id is used twice", ErrorCode::Conflict};
    std::vector<SceneObject> out;
    std::vector<char> state(objects.size());  // 1 while its parents are being placed, 2 when it is placed.
    for (std::size_t first = 0; first < objects.size(); ++first) {
        std::vector<std::size_t> chain;
        for (std::size_t i = first; state[i] != 2;) {
            const auto where = "object \"" + objects[i].name + "\"";
            if (state[i] == 1) throw Wrong{where, "is its own ancestor", ErrorCode::Cycle};
            state[i] = 1;
            chain.push_back(i);
            if (!objects[i].parent) break;
            const auto parent = index.find(*objects[i].parent);
            if (parent == index.end()) throw Wrong{where + " parent", "no object of this scene has the id " + objects[i].parent->text(), ErrorCode::MissingInput};
            if (objects[parent->second].flat != objects[i].flat) throw Wrong{where, "a 2D object and a 3D object cannot hang on each other"};
            i = parent->second;
        }
        for (; !chain.empty(); chain.pop_back()) {
            state[chain.back()] = 2;
            out.push_back(std::move(objects[chain.back()]));
        }
    }
    return out;
}
}  // namespace

Result<Scene> parseScene(std::string_view text, const std::string& path) {
    try {
        const auto doc = Json::parse(text);
        if (const auto& version = need(doc, "version", "scene"); version != 2) throw Wrong{"version", "expected 2", ErrorCode::Unsupported};
        Scene out{idOf<SceneId>(need(doc, "sceneId", "scene"), "sceneId"), path, base::hex(base::Hasher{}.text(text).value())};
        const auto registry = schema::builtins();
        const auto& list = need(doc, "objects", "scene");
        if (!list.is_array()) throw Wrong{"objects", "expected an array"};
        std::vector<SceneObject> objects;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto name = list[i].is_object() && list[i].contains("name") && list[i].at("name").is_string() ? "\"" + list[i].at("name").get<std::string>() + "\"" : std::to_string(i);
            objects.push_back(objectOf(registry, list[i], "object " + name));
        }
        out.objects = ordered(std::move(objects));
        if (!doc.contains("overrides")) return out;
        const auto& overrides = doc.at("overrides");
        const auto known = [&](const ObjectId& id) { return std::any_of(out.objects.begin(), out.objects.end(), [&](const SceneObject& o) { return o.id == id; }); };
        const auto& edits = need(overrides, "edits", "overrides");
        for (std::size_t i = 0; i < edits.size(); ++i) {
            const auto where = "overrides.edits[" + std::to_string(i) + "]";
            const auto member = memberOf(edits[i], where);
            const auto& field = need(edits[i], "field", where);
            const auto name = field.is_string() ? field.get<std::string>() : std::string{};
            const auto kind = kindOf(name, where + ".field");
            const auto& pinned = need(edits[i], "pinned", where);
            if (!pinned.is_boolean()) throw Wrong{where + ".pinned", "expected true or false"};
            out.edits[member].push_back({name, editValue(kind, name, need(edits[i], "base", where), where + ".base"),
                                         editValue(kind, name, need(edits[i], "edited", where), where + ".edited"), pinned.get<bool>()});
        }
        const auto& extractions = need(overrides, "extractions", "overrides");
        for (std::size_t i = 0; i < extractions.size(); ++i) {
            const auto where = "overrides.extractions[" + std::to_string(i) + "]";
            const auto object = idOf<ObjectId>(need(extractions[i], "object", where), where + ".object");
            if (!known(object))
                throw Wrong{where + ".object", "no object of this scene has this id", ErrorCode::MissingInput};
            out.extracted.emplace(memberOf(extractions[i], where), object);
        }
        return out;
    } catch (const Wrong& wrong) {
        return Error{wrong.code, path + ": " + wrong.where, wrong.what};
    } catch (const Json::exception& error) {
        return Error{ErrorCode::Corrupt, path, std::string("invalid JSON: ") + error.what()};
    }
}

ObjectId mapObject(std::string_view key) {
    return *ObjectId::decode(base::sha256("haniya scene " + std::string(key)).substr(0, 32));
}

Result<ShownAsset> shownAsset(const std::vector<AssetEntry>& assets, AssetId id) {
    const auto it = std::find_if(assets.begin(), assets.end(), [&](const AssetEntry& a) { return a.id == id; });
    if (it == assets.end()) return Error{ErrorCode::MissingInput, id.text(), "project.haniya lists no asset with this id"};
    if (!it->content.empty()) return ShownAsset{it->content, it->member};
    return ShownAsset{"file:" + it->path, it->member};
}

Status resolve(Scene& scene, const std::vector<AssetEntry>& assets) {
    for (auto& object : scene.objects) {
        if (!object.asset) continue;
        auto shown = shownAsset(assets, *object.asset);
        if (auto* error = std::get_if<Error>(&shown)) return Error{error->code, scene.path + ": object \"" + object.name + "\" engine.Visual.asset", error->message + ": " + error->path};
        std::tie(object.content, object.only) = std::pair(std::get<ShownAsset>(shown).content, std::get<ShownAsset>(shown).member);
    }
    return {};
}

Result<Scene> readScene(const ProjectManifest& manifest, const SceneEntry& entry, const content::FileReader& reader) {
    auto bytes = reader ? reader(entry.path) : readProjectFile(manifest.root, entry.path, {});
    if (auto* error = std::get_if<Error>(&bytes)) return *error;
    const auto& data = std::get<0>(bytes);
    auto scene = parseScene({reinterpret_cast<const char*>(data.data()), data.size()}, entry.path);
    if (std::holds_alternative<Error>(scene)) return scene;
    if (std::get<Scene>(scene).id != entry.id) return Error{ErrorCode::Conflict, entry.path + ": sceneId", "differs from the id that project.haniya gives this scene"};
    if (auto error = resolve(std::get<Scene>(scene), manifest.assets)) return *error;
    return scene;
}

Result<Scenes> readScenes(const ProjectManifest& manifest) {
    Scenes out;
    for (const auto& entry : manifest.scenes) {
        auto scene = readScene(manifest, entry);
        if (auto* error = std::get_if<Error>(&scene)) return *error;
        out.emplace(entry.name, std::get<Scene>(std::move(scene)));
    }
    return out;
}

std::string startScene(const ProjectManifest& manifest) {
    const auto it = std::find_if(manifest.scenes.begin(), manifest.scenes.end(), [&](const SceneEntry& s) { return s.id == manifest.startScene; });
    return it == manifest.scenes.end() ? std::string{} : it->name;
}

Status startWith(ProjectManifest& manifest, const std::string& scene) {
    std::string all;
    for (const auto& s : manifest.scenes) {
        if (s.name == scene) return manifest.startScene = s.id, Status{};
        all += (all.empty() ? "" : ", ") + s.name;
    }
    return Error{ErrorCode::MissingInput, scene, all.empty() ? "the project has no scene files" : "there is no scene file with this name; the project has " + all};
}

std::vector<content::Node> sceneContent(const Scenes& scenes, const std::vector<AssetEntry>& assets, const assets::Importers& importers) {
    std::vector<content::Node> out;
    std::set<std::string> known;
    for (const auto& [name, scene] : scenes) {
        for (const auto& object : scene.objects) {
            if (!object.asset) continue;
            const auto entry = std::find_if(assets.begin(), assets.end(), [&](const AssetEntry& a) { return a.id == *object.asset; });
            const auto& key = object.content;
            if (entry->path.empty() || !known.insert(key).second) continue;
            const auto* importer = importers.find(entry->path);
            content::Node node;
            node.location = scene.path;
            node.options["path"] = entry->path;
            node.onDemand = true;
            if (importer && importer->kind() == assets::Kind::Image) {
                // Seen from the front as it is in the file; a model needs a mesh to show it on.
                node.key = "image:" + entry->path;
                node.op = "asset.texture";
                node.options["wrap"] = "clamp";
                node.internal = true;
                content::Node sprite;
                sprite.key = key;
                sprite.op = "scene.sprite";
                sprite.location = scene.path;
                sprite.inputs = {node.key};
                sprite.memberPath = {key};
                sprite.onDemand = true;
                out.push_back(std::move(node));
                out.push_back(std::move(sprite));
            } else {
                node.key = key;
                node.op = "asset.model";
                node.memberPath = {key};
                out.push_back(std::move(node));
            }
        }
    }
    for (const auto& [name, scene] : scenes) {
        content::Node node;
        node.key = name;
        node.op = "scene.file";
        node.location = scene.path;
        node.options = {{"path", scene.path}, {"digest", scene.digest}};
        node.memberPath = {name};
        node.onDemand = true;
        node.inputs = content::shownBy(scene);
        node.blobs["value"] = content::encode(content::Value{scene});
        out.push_back(std::move(node));
    }
    return out;
}

std::vector<world::Binding> sceneBindings(std::span<const content::Node> nodes) {
    std::vector<world::Binding> out;
    for (const auto& node : nodes) if (node.op == "scene.file") out.push_back({"scene", node.options.at("path"), node.options.at("digest")});
    return out;
}

content::Status addSceneOperators(content::Registry& registry) {
    if (auto error = content::addSceneContent(registry)) return error;
    content::Operator sprite;
    sprite.version = 1;
    sprite.category = "scene";  // Scene files use it, modules have CanvasTexture and meshes.
    sprite.summary = "An image as a model of one upright rectangle.";
    sprite.inputs = 1;
    sprite.inputKinds = {"image"};
    sprite.outputKind = "model";
    sprite.evaluate = [](const content::Request& request) -> Result<content::Value> {
        const auto& image = std::get<content::ImageAsset>(*request.inputs[0]);
        const float x = float(image.texture.width) / 2, y = float(image.texture.height) / 2;
        content::ModelAsset out;
        out.images = {image};
        content::MaterialAsset material{"material", "image", {}, {}};
        material.data.unlit = true;
        material.data.doubleSided = true;
        material.data.alpha = image.alpha ? render::AlphaMode::Blend : render::AlphaMode::Opaque;
        material.textures = {{"baseColor", 0, content::Usage::Color, "rgba"}};
        out.materials = {std::move(material)};
        content::MeshAsset mesh{"mesh", "image", {}, {}};
        mesh.data.positions = {{-x, -y, 0}, {x, -y, 0}, {x, y, 0}, {-x, y, 0}};
        mesh.data.normals.assign(4, {0, 0, 1});
        mesh.data.uvs = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        mesh.data.indices = {0, 1, 2, 0, 2, 3};
        mesh.materials = {0};
        out.meshes = {std::move(mesh)};
        out.nodes.push_back({"image", "image", -1, {}, {0}});
        out.facts.units = "pixel";
        out.facts.bounds = {{-x, -y, 0}, {x, y, 0}};
        return content::Value{std::move(out)};
    };
    return registry.add("scene.sprite", std::move(sprite));
}
}
