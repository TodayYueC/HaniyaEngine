// What Lib/Scene.js needs: descriptions of materials and scenes as content nodes, and for the host the
// way back from content to entities.
#include "Scenes.hpp"
#include <haniya/content/Evaluate.hpp>
#include <haniya/base/Sha256.hpp>
#include <haniya/content/Codec.hpp>

namespace haniya::script {
namespace {
JSValue declareValue(JSContext* ctx, const char* op, content::Value value, std::vector<std::string> inputs) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering) return throwError(ctx, Error{ErrorCode::Locked, op, "content must be declared at module load"});
    content::Node node;
    node.op = op;
    node.inputs = std::move(inputs);
    node.blobs["value"] = content::encode(value);
    return declareNode(ctx, *inst, std::move(node));
}

// What makes the content of a node, whatever its name and place: equal ones give equal content.
const std::string& recipe(Instance& inst, const std::string& key) {
    auto& known = inst.recipes[key];
    if (!known.empty()) return known;
    const auto* found = findNodeByKey(inst, key);
    if (!found || !found->internal) return known = "named " + key;
    auto node = *found;
    node.key = "node";  // The codec takes no node without a name.
    node.location.clear();
    node.memberPath.clear();
    for (auto& input : node.inputs) input = recipe(inst, input);
    const auto bytes = content::encode(std::vector<content::Node>{std::move(node)});
    return inst.recipes[key] = base::sha256(std::span<const std::uint8_t>(bytes));
}

// name(key, node): content of its own under this name, or what has the same content and a name already.
JSValue jsName(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto from = assetKeyOf(ctx, argv[1]);
    const auto* node = findNodeByKey(*inst, from);
    if (!node || !node->internal) return JS_DupValue(ctx, argv[1]);
    const auto [it, fresh] = inst->sharedContent.try_emplace(recipe(*inst, from), jsReadString(ctx, argv[0]));
    if (!fresh) return makeNodeRef(ctx, it->second, node->op);
    JSValue made = defineAsset(ctx, 2, argv, JS_UNDEFINED, false);
    if (!JS_IsException(made)) inst->contentNodes.back().onDemand = inst->sharedOnDemand;
    return made;
}
// begin(on demand): a new scene or material, whose content is shared inside it.
JSValue jsBegin(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    inst->recipes.clear();
    inst->sharedContent.clear();
    inst->sharedOnDemand = JS_ToBool(ctx, argv[0]) != 0;
    return JS_UNDEFINED;
}

// material(description without images, [[name, belongs to the shader, key of the image]])
JSValue jsMaterial(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    content::SurfaceAsset out;
    if (auto err = parseMaterialDesc(ctx, argv[0], out.data, nullptr)) return throwError(ctx, *err);
    if (!out.data.buffers.empty())
        return throwError(ctx, Error{ErrorCode::Unsupported, "material.buffers", "buffers belong to a running game; give them in a step: ctx.replaceMaterial(material, { from: material, buffers })"});
    std::vector<std::string> inputs;
    if (auto err = eachElement(ctx, argv[1], [&](std::uint32_t, JSValueConst item) -> Status {
            std::vector<std::string> parts(3);
            bool ofShader = false;
            for (std::uint32_t i = 0; i < 3; ++i) {
                JSValue v = JS_GetPropertyUint32(ctx, item, i);
                if (i == 1) ofShader = JS_ToBool(ctx, v) != 0;
                else parts[i] = jsReadString(ctx, v);
                JS_FreeValue(ctx, v);
            }
            inputs.push_back(parts[2]);
            out.textures.push_back({parts[0], ofShader, parts[2]});
            return {};
        }))
        return throwError(ctx, *err);
    return declareValue(ctx, "scene.material", std::move(out), std::move(inputs));
}

Result<content::SceneValue> sceneValue(JSContext* ctx, JSValueConst v, FieldKind kind, std::uint64_t worldId, const std::string& path) {
    if (kind == FieldKind::Entity) {
        if (JS_IsObject(v)) {
            const auto member = jsReadStringProp(ctx, v, "__member");
            if (member.empty()) return Error{ErrorCode::InvalidValue, path, "expected an object of this scene"};
            return content::SceneValue{content::SceneMember{member}};
        }
        std::uint64_t id = 1;
        if (!JS_IsBigInt(v) || JS_ToBigUint64(ctx, &id, v) != 0 || id != 0)
            return Error{ErrorCode::InvalidValue, path, "expected an object of this scene or NULL_ENTITY; other entities exist in a running game only"};
        return content::SceneValue{content::SceneMember{}};
    }
    auto parsed = jsToFieldValue(ctx, v, kind, worldId, path);
    if (auto* err = std::get_if<Error>(&parsed)) return *err;
    return std::visit([](const auto& value) -> content::SceneValue {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::string>) return value;
        else if constexpr (std::is_arithmetic_v<T>) return double(value);
        else return std::vector<double>(value.begin(), value.end());
    }, std::get<FieldValue>(parsed));
}

Status readComponent(JSContext* ctx, Instance& inst, JSValueConst item, const std::string& owner, std::vector<content::SceneComponent>& out) {
    JSValue nameValue = JS_GetPropertyUint32(ctx, item, 0), data = JS_GetPropertyUint32(ctx, item, 1);
    content::SceneComponent component{jsReadString(ctx, nameValue), {}};
    JS_FreeValue(ctx, nameValue);
    const auto known = inst.componentByName.find(component.name);
    Status err;
    if (known == inst.componentByName.end())
        err = Error{ErrorCode::MissingComponent, owner, component.name.empty() ? "expected a component that defineComponent returned" : "unknown component " + component.name};
    else
        err = forEachJsOwnProp(ctx, data, component.name, [&](const std::string& key, JSValueConst value) -> Status {
            const auto& fields = inst.components[known->second].fields;
            const auto field = std::find_if(fields.begin(), fields.end(), [&](const FieldDesc& f) { return f.name == key; });
            const auto path = owner + ": " + component.name + "." + key;
            if (field == fields.end()) return Error{ErrorCode::InvalidValue, path, "component has no such field"};
            if (JS_IsUndefined(value)) return {};
            auto read = sceneValue(ctx, value, field->kind, inst.host->simulation->world().id(), path);
            if (auto* e = std::get_if<Error>(&read)) return *e;
            component.fields[key] = std::get<0>(std::move(read));
            return {};
        });
    JS_FreeValue(ctx, data);
    out.push_back(std::move(component));
    return err;
}

Status readObject(JSContext* ctx, Instance& inst, JSValueConst item, content::PlacedObject& out) {
    out.key = jsReadStringProp(ctx, item, "key");
    out.location = jsReadStringProp(ctx, item, "location");
    const auto at = [&](Status err) {  // Names the object besides the field.
        if (err) err->path = out.key + ": " + err->path;
        return err;
    };
    const auto with = [&](const char* name, auto&& read) -> Status {
        JSValue v = JS_GetPropertyStr(ctx, item, name);
        auto err = JS_IsUndefined(v) || JS_IsNull(v) ? Status{} : read(v);
        JS_FreeValue(ctx, v);
        return err;
    };
    for (const auto& [name, to] : {std::pair{JsName{"parent"}, &out.parent}, std::pair{JsName{"mesh"}, &out.mesh}, std::pair{JsName{"model"}, &out.model}})
        if (auto err = jsOptInt32(ctx, item, name, *to, name.text)) return at(err);
    if (auto err = jsOptBool(ctx, item, "visible", out.visible, "visible")) return at(err);
    if (auto err = with("transform", [&](JSValueConst v) -> Status {
            auto place = parseTransformJs(ctx, v);
            if (auto* e = std::get_if<Error>(&place)) return *e;
            out.local = std::get<0>(place);
            return {};
        })) return at(err);
    if (auto err = with("look", [&](JSValueConst v) -> Status {
            render::MeshInstance look;
            if (auto e = patchMeshInstance(ctx, look, v, false)) return e;
            out.tint = look.tint, out.params = look.params, out.layers = look.layers, out.castShadows = look.castShadows, out.pickable = look.pickable;
            return {};
        })) return at(err);
    if (auto err = with("light", [&](JSValueConst v) { return patchLight(ctx, out.light.emplace(), v); })) return at(err);
    if (auto err = with("lens", [&](JSValueConst v) { return patchLens(ctx, out.lens.emplace(), v); })) return at(err);
    if (auto err = with("canvas", [&](JSValueConst v) { return patchCanvas(ctx, out.canvas.emplace(), v); })) return at(err);
    if (auto err = with("materials", [&](JSValueConst v) {
            return eachElement(ctx, v, [&](std::uint32_t, JSValueConst index) -> Status { return JS_ToUint32(ctx, &out.materials.emplace_back(), index), Status{}; });
        })) return err;
    return with("components", [&](JSValueConst v) {
        return eachElement(ctx, v, [&](std::uint32_t, JSValueConst each) { return readComponent(ctx, inst, each, out.key, out.components); });
    });
}

// scene(keys of what it shows, its objects, whether it is in the world by itself)
JSValue jsScene(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    content::SceneAsset out;
    out.automatic = JS_ToBool(ctx, argv[2]) != 0;
    if (auto err = eachElement(ctx, argv[0], [&](std::uint32_t, JSValueConst v) -> Status { out.assets.push_back(jsReadString(ctx, v)); return {}; })) return throwError(ctx, *err);
    if (auto err = eachElement(ctx, argv[1], [&](std::uint32_t, JSValueConst v) {
            auto failed = readObject(ctx, *inst, v, out.objects.emplace_back());
            // Where the object is written says more than where defineScene ends.
            if (failed && !out.objects.back().location.empty()) failed->message = out.objects.back().location + ": " + failed->message;
            return failed;
        })) return throwError(ctx, *err);
    auto inputs = out.assets;
    return declareValue(ctx, "scene.map", std::move(out), std::move(inputs));
}

JSValue jsHere(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    const auto place = callerChain(ctx);
    return JS_NewStringLen(ctx, place.data(), place.size());
}

const char* expected(FieldKind kind) {
    switch (kind) {
    case FieldKind::Bool: return "true or false";
    case FieldKind::Vec2: return "2 numbers";
    case FieldKind::Vec3: return "3 numbers";
    case FieldKind::Vec4: return "4 numbers";
    case FieldKind::Entity: return "an object of the scene";
    case FieldKind::String: return "text";
    default: return "a number";
    }
}
std::optional<FieldValue> fieldValue(const content::SceneValue& value, FieldKind kind, const std::function<std::optional<EntityHandle>(const std::string&)>& member) {
    if (const auto* n = std::get_if<double>(&value)) {
        if (kind == FieldKind::F32) return float(*n);
        if (kind == FieldKind::F64) return *n;
        if (kind == FieldKind::I32 && *n == double(std::int32_t(*n))) return std::int32_t(*n);
    } else if (const auto* b = std::get_if<bool>(&value)) {
        if (kind == FieldKind::Bool) return *b;
    } else if (const auto* s = std::get_if<std::string>(&value)) {
        if (kind == FieldKind::String) return *s;
    } else if (const auto* m = std::get_if<content::SceneMember>(&value)) {
        if (kind != FieldKind::Entity) return {};
        const auto entity = m->key.empty() ? EntityHandle{} : member(m->key).value_or(EntityHandle{});
        return std::uint64_t(entity.generation) << 32 | (entity.valid() ? entity.slot : 0);
    } else {
        const auto& v = std::get<std::vector<double>>(value);
        const auto fill = [&](auto array) -> std::optional<FieldValue> {
            if (v.size() != array.size()) return {};
            std::transform(v.begin(), v.end(), array.begin(), [](double each) { return float(each); });
            return FieldValue{array};
        };
        if (kind == FieldKind::Vec2) return fill(std::array<float, 2>{});
        if (kind == FieldKind::Vec3) return fill(std::array<float, 3>{});
        if (kind == FieldKind::Vec4) return fill(std::array<float, 4>{});
    }
    return {};
}
}  // namespace

Result<std::vector<FieldValue>> componentRow(const ComponentDesc& desc, const content::SceneComponent& component, const std::function<std::optional<EntityHandle>(const std::string&)>& member) {
    const auto& fields = desc.fields;
    std::vector<FieldValue> values;
    for (const auto& f : fields) values.push_back(f.fallback);
    for (const auto& [name, value] : component.fields) {
        const auto field = std::find_if(fields.begin(), fields.end(), [&](const FieldDesc& f) { return f.name == name; });
        const auto path = component.name + "." + name;
        if (field == fields.end()) return Error{ErrorCode::InvalidValue, path, "component has no such field"};
        auto made = fieldValue(value, field->kind, member);
        if (!made) return Error{ErrorCode::InvalidValue, path, "expected " + std::string(expected(field->kind))};
        values[std::size_t(field - fields.begin())] = std::move(*made);
    }
    return values;
}

Status eachElement(JSContext* ctx, JSValueConst list, const std::function<Status(std::uint32_t, JSValueConst)>& fn) {
    if (!JS_IsArray(list)) return Error{ErrorCode::InvalidValue, {}, "expected a list"};
    std::int64_t count = 0;
    JS_GetLength(ctx, list, &count);
    for (std::uint32_t i = 0; i < count; ++i) {
        JSValue item = JS_GetPropertyUint32(ctx, list, i);
        auto err = fn(i, item);
        JS_FreeValue(ctx, item);
        if (err) return err;
    }
    return {};
}

void attachSceneNatives(JSContext* ctx, JSValue native) {
    JS_SetPropertyStr(ctx, native, "material", JS_NewCFunction(ctx, jsMaterial, "material", 2));
    JS_SetPropertyStr(ctx, native, "scene", JS_NewCFunction(ctx, jsScene, "scene", 3));
    JS_SetPropertyStr(ctx, native, "name", JS_NewCFunction(ctx, jsName, "name", 2));
    JS_SetPropertyStr(ctx, native, "begin", JS_NewCFunction(ctx, jsBegin, "begin", 1));
    JS_SetPropertyStr(ctx, native, "here", JS_NewCFunction(ctx, jsHere, "here", 0));
    JS_SetPropertyStr(ctx, native, "mesh", operatorFunction(ctx, "mesh"));
}

std::vector<Host::SceneContent> Host::scenes() const {
    std::vector<SceneContent> out;
    const auto* inst = impl_->active.get();
    if (!inst || !inst->contentGraph) return out;
    for (const auto& [key, product] : inst->contentGraph->products())
        if (const auto* scene = product.internal ? nullptr : std::get_if<content::SceneAsset>(product.value.get()))
            out.push_back({key, product.location, std::shared_ptr<const content::SceneAsset>(product.value, scene)});
    return out;
}

std::optional<render::MaterialHandle> Host::material(const std::string& key) const {
    const auto* inst = impl_->active.get();
    if (!inst) return {};
    const auto it = inst->uploadedAssets.find(key);
    if (it == inst->uploadedAssets.end() || it->second.materials.empty()) return {};
    return it->second.materials.front();
}

Status Host::setComponent(EntityHandle entity, const content::SceneComponent& component, const std::function<std::optional<EntityHandle>(const std::string&)>& member) {
    auto& world = impl_->simulation->world();
    const auto type = impl_->componentTypes.find(component.name);
    auto* pool = type == impl_->componentTypes.end() ? nullptr : dynamic_cast<TypedPool*>(world.mutablePool(type->second));
    if (!pool) return Error{ErrorCode::MissingComponent, component.name, "the modules define no such component"};
    auto row = componentRow(pool->desc(), component, member);
    if (auto* error = std::get_if<Error>(&row)) return *error;
    const auto& values = std::get<std::vector<FieldValue>>(row);
    if (const auto at = pool->rowOf(entity.slot)) pool->writeRow(*at, values);
    else pool->insertRow(entity, values);
    return {};
}

bool Host::setSceneContent(std::vector<content::Node> nodes, std::string start, std::vector<world::Binding> bindings) {
    auto& services = impl_->services;
    auto& inst = *impl_->active;
    services.extraBindings = std::move(bindings);
    services.startScene = start;
    for (auto& scene : impl_->scenes) if (!scene.id) scene.name = start;
    const auto before = std::exchange(services.content, std::move(nodes));
    const auto split = [](const std::vector<content::Node>& all) {
        std::pair<std::vector<content::Node>, std::map<std::string, const content::Node*>> out;
        for (const auto& node : all) node.op == "scene.file" ? void(out.second.emplace(node.key, &node)) : out.first.push_back(node);
        return out;
    };
    const auto [filesBefore, scenesBefore] = split(before);
    const auto [files, scenes] = split(services.content);
    if (content::encode(filesBefore) != content::encode(files)) return true;
    for (const auto& [key, node] : scenesBefore) if (!scenes.contains(key)) return true;
    // Only what the scenes say is different, so the modules can stay as they are.
    std::vector<std::string> changed;
    for (const auto& [key, node] : scenes) {
        if (const auto old = scenesBefore.find(key); old == scenesBefore.end()) {
            if (!inst.contentKeys.emplace(key, inst.contentNodes.size()).second) return true;
            inst.contentNodes.push_back(*node);
        } else if (content::encode(std::vector{*old->second}) != content::encode(std::vector{*node})) {
            inst.contentNodes[inst.contentKeys.at(key)] = *node;
            changed.push_back(key);
        }
    }
    leaveOutMissing(inst);
    if (findSceneCycle(inst)) return true;
    const auto there = [&](const std::string& key) { return inst.contentGraph && inst.contentGraph->products().contains(key); };
    for (const auto i : madeOf(inst, sceneRoots(*impl_, false))) if (const auto& node = inst.contentNodes[i]; !node.internal && !there(node.key)) return true;
    for (const auto& key : changed) {
        if (!there(key)) continue;
        const auto& node = inst.contentNodes[inst.contentKeys.at(key)];
        std::vector<const content::Product*> inputs;
        for (const auto& input : node.inputs) {
            if (!there(input)) return true;
            inputs.push_back(&inst.contentGraph->products().at(input));
        }
        content::Files none;
        auto product = content::makeProduct({impl_->registry, inst.entry, impl_->sessionSeed, {}, {}}, node, inputs, {}, none, contentLimit(inst));
        if (std::holds_alternative<Error>(product)) return true;  // Which says what is wrong.
        inst.contentGraph->remove(key);
        if (inst.contentGraph->add({std::get<0>(std::move(product))}, {key})) return true;
    }
    ++impl_->contentTurn;
    return false;
}

void Host::removeComponent(EntityHandle entity, const std::string& name) {
    const auto type = impl_->componentTypes.find(name);
    if (type == impl_->componentTypes.end()) return;
    auto* pool = impl_->simulation->world().mutablePool(type->second);
    if (pool && pool->contains(entity.slot)) pool->erase(entity.slot);
}
}  // namespace haniya::script
