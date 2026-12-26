#include <haniya/content/Scene.hpp>
#include <haniya/base/Digest.hpp>
#include <haniya/content/Codec.hpp>
#include <haniya/content/SceneFile.hpp>
#include <algorithm>
#include <set>

namespace haniya::content {
namespace {
Error wrong(std::string path, std::string message, ErrorCode code = ErrorCode::InvalidValue) { return {code, std::move(path), std::move(message)}; }

// The handles of a material's textures are known when it is uploaded; until then any will do.
render::MaterialData filled(render::MaterialData data, const std::vector<SurfaceTexture>& textures) {
    for (const auto& t : textures) {
        if (t.ofShader) data.textures[t.name].texture = {1, 1};
        else data.texture(*materialTexture(t.name)) = {1, 1};
    }
    return data;
}

template<class T> Result<Value> encoded(const Request& request) {
    const auto* bytes = request.blob("value");
    if (!bytes) return wrong({}, "is made by defineScene, defineMaterial and scene files");
    auto value = decodeValue(*bytes, std::string(request.key));
    if (auto* error = std::get_if<Error>(&value)) return *error;
    if (!std::holds_alternative<T>(std::get<Value>(value))) return wrong({}, "holds another kind of content");
    return value;
}

Result<Value> surface(const Request& request) {
    auto value = encoded<SurfaceAsset>(request);
    if (auto* error = std::get_if<Error>(&value)) return *error;
    const auto& textures = std::get<SurfaceAsset>(std::get<Value>(value)).textures;
    for (std::size_t i = 0; i < request.inputs.size() && i < textures.size(); ++i)
        if (valueKind(*request.inputs[i]) != "image")
            return wrong(textures[i].name, textures[i].image + " is " + std::string(valueKind(*request.inputs[i])) + " content, not an image");
    return value;
}

Result<Value> scene(const Request& request) {
    auto value = encoded<SceneAsset>(request);
    if (auto* error = std::get_if<Error>(&value)) return *error;
    const auto& scene = std::get<SceneAsset>(std::get<Value>(value));
    const auto kindOf = [&](std::size_t asset) { return asset < request.inputs.size() ? valueKind(*request.inputs[asset]) : "missing"; };
    for (const auto& object : scene.objects) {
        if (const auto m = std::size_t(object.model); object.model >= 0 && kindOf(m) != "model" && kindOf(m) != "scene")
            return wrong(object.key, scene.assets.at(m) + " is " + std::string(kindOf(m)) + " content, not a model or a scene");
        if (const auto m = std::size_t(object.mesh); object.mesh >= 0 && kindOf(m) != "model")
            return wrong(object.key, scene.assets.at(m) + " is " + std::string(kindOf(m)) + " content, not a model" + (kindOf(m) == "scene" ? "; show a scene with model: instead of mesh:" : ""));
        for (const auto material : object.materials)
            if (kindOf(material) != "material" && kindOf(material) != "model")
                return wrong(object.key + ".material", scene.assets.at(material) + " is " + std::string(kindOf(material)) + " content, not a material");
        if (object.mesh < 0) continue;
        const auto& model = std::get<ModelAsset>(*request.inputs[std::size_t(object.mesh)]);
        if (model.meshes.empty()) return wrong(object.key, scene.assets.at(std::size_t(object.mesh)) + " has no mesh");
        const auto slots = model.meshes.front().materials.size();
        if (object.materials.size() > slots && object.materials.size() > 1)
            return wrong(object.key + ".materials", "gives " + std::to_string(object.materials.size()) + " materials to a mesh with " + std::to_string(slots) + " slots");
    }
    return value;
}

}  // namespace

std::vector<std::string> shownBy(const SceneFile& scene) {
    std::set<std::string> out;
    for (const auto& object : scene.objects) if (!object.content.empty()) out.insert(object.content);
    return {out.begin(), out.end()};
}

bool same(const std::optional<render::Light>& x, const std::optional<render::Light>& y) noexcept {
    return x.has_value() == y.has_value() && (!x || (x->kind == y->kind && x->color == y->color && x->intensity == y->intensity && x->range == y->range &&
                                                     x->inner == y->inner && x->outer == y->outer && x->castShadows == y->castShadows && x->natural == y->natural && x->layers == y->layers && x->radius == y->radius));
}
bool same(const std::optional<render::Lens>& x, const std::optional<render::Lens>& y) noexcept {
    return x.has_value() == y.has_value() && (!x || (x->orthographic == y->orthographic && x->fovY == y->fovY && x->height == y->height && x->nearPlane == y->nearPlane &&
                                                     x->farPlane == y->farPlane && x->layers == y->layers && x->viewport == y->viewport && x->order == y->order && x->projection == y->projection));
}
bool same(const std::optional<render::Canvas>& x, const std::optional<render::Canvas>& y) noexcept {
    return x.has_value() == y.has_value() && (!x || (x->layer == y->layer && x->order == y->order && x->clip == y->clip && x->scissor == y->scissor));
}
bool ObjectData::operator==(const ObjectData& o) const noexcept {
    return tint == o.tint && params == o.params && layers == o.layers && castShadows == o.castShadows && pickable == o.pickable && visible == o.visible &&
           same(light, o.light) && same(lens, o.lens) && same(canvas, o.canvas) && components == o.components;
}
bool same(const PlacedObject& a, const PlacedObject& b) noexcept {
    return a.key == b.key && a.parent == b.parent && a.local == b.local && a.model == b.model && a.mesh == b.mesh && a.materials == b.materials &&
           static_cast<const ObjectData&>(a) == static_cast<const ObjectData&>(b);
}
bool PlacedObject::operator==(const PlacedObject& o) const noexcept { return same(*this, o) && location == o.location; }

Status validate(const SurfaceAsset& a) {
    std::set<std::pair<bool, std::string>> names;
    for (const auto& t : a.textures) {
        if (t.image.empty()) return wrong(t.name, "names no image");
        if (!t.ofShader && !materialTexture(t.name)) return wrong(t.name, "unknown texture role");
        if (!names.emplace(t.ofShader, t.name).second) return wrong(t.name, "is given twice", ErrorCode::Conflict);
    }
    if (!a.data.buffers.empty()) return wrong("material.buffers", "buffers belong to a running game; give them in a step, with ctx.replaceMaterial(material, { from: material, buffers })", ErrorCode::Unsupported);
    return render::validate(filled(a.data, a.textures));
}

Status validate(const ObjectData& o) {
    if (o.light) if (auto error = render::validate(*o.light)) return error;
    if (o.lens) if (auto error = render::validate(*o.lens)) return error;
    std::set<std::string_view> names;
    for (const auto& c : o.components) if (c.name.empty() || !names.insert(c.name).second) return wrong("components", "has " + c.name + " twice", ErrorCode::Conflict);
    return {};
}

Status validate(const SceneAsset& a) {
    std::set<std::string_view> keys;
    for (std::size_t i = 0; i < a.objects.size(); ++i) {
        const auto& o = a.objects[i];
        if (o.key.empty()) return wrong("objects/" + std::to_string(i), "an object needs a name");
        if (!keys.insert(o.key).second) return wrong(o.key, "two objects have this name", ErrorCode::Conflict);
        if (o.parent < -1 || o.parent >= std::int32_t(i)) return wrong(o.key, "parents must come before their children");
        const auto group = o.key.rfind('/');
        if (o.parent < 0 ? group != std::string::npos : o.key.compare(0, group, a.objects[std::size_t(o.parent)].key) != 0)
            return wrong(o.key, "its name must start with that of its parent");
        if (!o.local.valid()) return wrong(o.key, "its transform is not finite or its rotation is no unit quaternion");
        if (o.model >= 0 && o.mesh >= 0) return wrong(o.key, "shows a model or a mesh, not both");
        for (const auto index : {o.model, o.mesh})
            if (index < -1 || index >= std::int32_t(a.assets.size())) return wrong(o.key, "shows content that is not listed", ErrorCode::OutOfRange);
        for (const auto index : o.materials) if (index >= a.assets.size()) return wrong(o.key, "wears content that is not listed", ErrorCode::OutOfRange);
        if (o.model >= 0 && o.materials.size() > 1) return wrong(o.key + ".materials", "a model takes one material for all of it");
        if (!o.materials.empty() && o.model < 0 && o.mesh < 0) return wrong(o.key + ".material", "there is no mesh to wear it");
        if (auto error = validate(static_cast<const ObjectData&>(o))) return wrong(o.key + ": " + error->path, error->message, error->code);
    }
    for (const auto& o : a.objects)
        for (const auto& c : o.components)
            for (const auto& [field, value] : c.fields)
                if (const auto* member = std::get_if<SceneMember>(&value); member && !member->key.empty() && !keys.contains(member->key))
                    return wrong(o.key + "." + c.name + "." + field, "no object of the scene is named " + member->key, ErrorCode::MissingInput);
    return {};
}

Status validate(const SceneFile& a) {
    std::set<base::ObjectId> known;
    for (const auto& o : a.objects) {
        if (o.parent && !known.contains(*o.parent)) return wrong(o.name, "parents must come before their children");
        if (!known.insert(o.id).second) return wrong(o.name, "its id is used twice", ErrorCode::Conflict);
        if (!o.local.valid()) return wrong(o.name, "its transform is not finite or its rotation is no unit quaternion");
    }
    return {};
}

// The encoded bytes hold every field, so they are what tells two of them apart.
std::uint64_t digest(const SurfaceAsset& a) {
    const auto bytes = encode(Value{a});
    return base::Hasher{}.text({reinterpret_cast<const char*>(bytes.data()), bytes.size()}).value();
}
std::uint64_t digest(const SceneAsset& a) {  // Of what is there, wherever it is written.
    auto placed = a;
    for (auto& object : placed.objects) object.location.clear();
    const auto bytes = encode(Value{std::move(placed)});
    return base::Hasher{}.text({reinterpret_cast<const char*>(bytes.data()), bytes.size()}).value();
}

bool SceneFile::operator==(const SceneFile& o) const { return encode(Value{*this}) == encode(Value{o}); }
std::uint64_t digest(const SceneFile& a) {
    const auto bytes = encode(Value{a});
    return base::Hasher{}.text({reinterpret_cast<const char*>(bytes.data()), bytes.size()}).value();
}

Status addSceneContent(Registry& registry) {
    const auto add = [&](const char* name, const char* kind, const char* summary, auto evaluate, Options options = {}) {
        Operator op;
        op.version = 1;
        op.category = "scene";
        op.summary = summary;
        op.maxInputs = SIZE_MAX;
        op.outputKind = kind;
        op.blobs["value"] = Element::Bytes;
        op.evaluate = evaluate;
        op.stringDefaults = std::move(options);
        return registry.add(name, std::move(op));
    };
    if (auto error = add("scene.material", "material", "A material that defineMaterial declares.", surface)) return error;
    if (auto error = add("scene.map", "scene", "The objects that defineScene places.", scene)) return error;
    // Recordings name the files by these.
    return add("scene.file", "scene", "The objects of a scene file.", encoded<SceneFile>, {{"path", ""}, {"digest", ""}});
}
}
