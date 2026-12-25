// ctx.model and ctx.spawnModel: content models, imported or generated, as entities.
#include "Internal.hpp"
#include <haniya/render/Names.hpp>
#include <haniya/script/ModelParts.hpp>

namespace haniya::script {
namespace {
struct Loaded {
    const content::ModelAsset* model{};
    const UploadedAsset* asset{};
    std::string key;
};

}  // namespace

Error noAsset(const Instance& inst, const std::string& key) {
    const auto made = inst.contentKeys.find(key);  // What gen.* and bake.* return belongs to what uses it, until it has a name.
    if (made != inst.contentKeys.end() && inst.contentNodes[made->second].internal)
        return {ErrorCode::MissingInput, key, "is content without a name; what defineAsset(\"name\", ...) returns can be used while the game runs"};
    if (made != inst.contentKeys.end() && inst.contentNodes[made->second].onDemand)
        return {ErrorCode::MissingInput, key, "is not loaded; it is declared with onDemand, so call ctx.assets.load(\"" + key + "\") first and use it once that is done"};
    return {ErrorCode::MissingInput, key, "content asset not found"};
}

Status notWaiting(const Instance& inst, const std::string& key) {
    const auto* node = findNodeByKey(inst, key);
    if (!node || !node->onDemand || inst.contentGraph->products().contains(key)) return {};
    return noAsset(inst, key);
}

namespace {

Result<Loaded> modelNamed(JSContext* ctx, Instance& inst, JSValueConst v, const char* op) {
    Loaded out;
    out.key = assetKeyOf(ctx, v);
    if (out.key.empty()) return Error{ErrorCode::InvalidValue, op, "expected an asset key or what asset.model returned"};
    const auto uploaded = inst.uploadedAssets.find(out.key);
    if (uploaded == inst.uploadedAssets.end()) return noAsset(inst, out.key);
    const auto& product = inst.contentGraph->products().at(out.key);
    out.asset = &uploaded->second;
    out.model = std::get_if<content::ModelAsset>(product.value.get());
    if (!out.model)
        return Error{ErrorCode::InvalidValue, out.key, "is " + std::string(content::valueKind(*product.value)) + " content, not a model"};
    return out;
}

JSValue numbers(JSContext* ctx, std::initializer_list<float> values) {
    JSValue out = JS_NewArray(ctx);
    std::uint32_t i = 0;
    for (const float v : values) JS_SetPropertyUint32(ctx, out, i++, JS_NewFloat64(ctx, double(v)));
    return out;
}
void put(JSContext* ctx, JSValue obj, const char* key, const std::string& text) {
    JS_SetPropertyStr(ctx, obj, key, JS_NewStringLen(ctx, text.data(), text.size()));
}
template<class List, class Make>
JSValue array(JSContext* ctx, const List& list, Make&& make) {
    JSValue out = JS_NewArray(ctx);
    for (std::size_t i = 0; i < list.size(); ++i) JS_SetPropertyUint32(ctx, out, std::uint32_t(i), make(i));
    return out;
}

}  // namespace

JSValue modelNodes(JSContext* ctx, const content::ModelAsset& model) {
    return array(ctx, model.nodes, [&](std::size_t i) {
        const auto& n = model.nodes[i];
        JSValue node = JS_NewObject(ctx);
        put(ctx, node, "key", n.key);
        put(ctx, node, "name", n.name);
        JS_SetPropertyStr(ctx, node, "parent", JS_NewInt32(ctx, n.parent));
        const auto& a = n.local;
        JS_SetPropertyStr(ctx, node, "matrix", numbers(ctx, {a.axis[0].x, a.axis[0].y, a.axis[0].z, 0, a.axis[1].x, a.axis[1].y, a.axis[1].z, 0,
                                                             a.axis[2].x, a.axis[2].y, a.axis[2].z, 0, a.origin.x, a.origin.y, a.origin.z, 1}));
        JS_SetPropertyStr(ctx, node, "meshes", array(ctx, n.meshes, [&](std::size_t k) { return JS_NewUint32(ctx, n.meshes[k]); }));
        return node;
    });
}

JSValue modelBounds(JSContext* ctx, const content::ModelAsset& model) {
    const auto& b = model.facts.bounds;
    JSValue bounds = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, bounds, "min", numbers(ctx, {b.low.x, b.low.y, b.low.z}));
    JS_SetPropertyStr(ctx, bounds, "max", numbers(ctx, {b.high.x, b.high.y, b.high.z}));
    return bounds;
}

namespace {
JSValue jsImage(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto key = argc ? assetKeyOf(ctx, argv[0]) : std::string{};
    if (key.empty()) return throwError(ctx, Error{ErrorCode::InvalidValue, "image", "expected an asset key or what asset.texture returned"});
    if (!inst->uploadedAssets.contains(key)) return throwError(ctx, noAsset(*inst, key));
    const auto& value = *inst->contentGraph->products().at(key).value;
    const auto* image = std::get_if<content::ImageAsset>(&value);
    if (!image) return throwError(ctx, Error{ErrorCode::InvalidValue, key, "is " + std::string(content::valueKind(value)) + " content, not an image"});
    const auto& t = image->texture;
    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "width", JS_NewUint32(ctx, t.width));
    JS_SetPropertyStr(ctx, out, "height", JS_NewUint32(ctx, t.height));
    JS_SetPropertyStr(ctx, out, "layers", JS_NewUint32(ctx, t.layers));
    put(ctx, out, "format", std::string(render::nameOf(t.format)));
    JS_SetPropertyStr(ctx, out, "alpha", JS_NewBool(ctx, image->alpha));
    if (image->frameSeconds.empty()) return out;
    JSValue frames = JS_NewObject(ctx);
    const auto count = std::uint32_t(image->frameSeconds.size()), columns = image->frameColumns;
    JS_SetPropertyStr(ctx, frames, "seconds", array(ctx, image->frameSeconds, [&](std::size_t i) { return JS_NewFloat64(ctx, double(image->frameSeconds[i])); }));
    if (columns) JS_SetPropertyStr(ctx, frames, "columns", JS_NewUint32(ctx, columns));
    JS_SetPropertyStr(ctx, frames, "width", JS_NewUint32(ctx, columns ? t.width / columns : t.width));
    JS_SetPropertyStr(ctx, frames, "height", JS_NewUint32(ctx, columns ? t.height / ((count + columns - 1) / columns) : t.height));
    JS_SetPropertyStr(ctx, out, "frames", frames);
    return out;
}

JSValue jsModel(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto found = modelNamed(ctx, *inst, argc ? argv[0] : JS_UNDEFINED, "model");
    if (auto* err = std::get_if<Error>(&found)) return throwError(ctx, *err);
    const auto& [model, asset, key] = std::get<Loaded>(found);
    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "nodes", modelNodes(ctx, *model));
    JS_SetPropertyStr(ctx, out, "meshes", array(ctx, model->meshes, [&](std::size_t i) {
        const auto& m = model->meshes[i];
        JSValue mesh = JS_NewObject(ctx);
        put(ctx, mesh, "key", m.key);
        put(ctx, mesh, "name", m.name);
        JS_SetPropertyStr(ctx, mesh, "mesh", packHandle(ctx, asset->meshes[i]));
        JS_SetPropertyStr(ctx, mesh, "materials", array(ctx, m.materials, [&](std::size_t k) { return packHandle(ctx, asset->materials[m.materials[k]]); }));
        return mesh;
    }));
    JS_SetPropertyStr(ctx, out, "materials", array(ctx, model->materials, [&](std::size_t i) {
        JSValue material = JS_NewObject(ctx);
        put(ctx, material, "key", model->materials[i].key);
        put(ctx, material, "name", model->materials[i].name);
        JS_SetPropertyStr(ctx, material, "material", packHandle(ctx, asset->materials[i]));
        return material;
    }));
    JS_SetPropertyStr(ctx, out, "textures", array(ctx, asset->textures, [&](std::size_t i) { return packHandle(ctx, asset->textures[i]); }));
    JS_SetPropertyStr(ctx, out, "bounds", modelBounds(ctx, *model));
    return out;
}

JSValue jsSpawnModel(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "spawnModel", "outside step"});
    auto found = modelNamed(ctx, *inst, argc ? argv[0] : JS_UNDEFINED, "spawnModel");
    if (auto* err = std::get_if<Error>(&found)) return throwError(ctx, *err);
    const auto& [model, asset, key] = std::get<Loaded>(found);
    world::Transform place;
    std::optional<world::Target> parent;
    std::string member = key;
    render::MeshInstance look;
    if (argc > 1 && !JS_IsUndefined(argv[1])) {
        if (!JS_IsObject(argv[1])) return throwError(ctx, Error{ErrorCode::InvalidValue, "spawnModel", "expected options object"});
        auto parsed = parseTransformJs(ctx, argv[1]);
        if (auto* err = std::get_if<Error>(&parsed)) return throwError(ctx, *err);
        place = std::get<world::Transform>(parsed);
        JSValue p = JS_GetPropertyStr(ctx, argv[1], "parent");
        Status e;
        if (!JS_IsUndefined(p) && !JS_IsNull(p)) {
            auto target = unpackTarget(ctx, p, *inst, "spawnModel.parent");
            if (auto* err = std::get_if<Error>(&target)) e = *err;
            else parent = std::get<world::Target>(target);
        }
        JS_FreeValue(ctx, p);
        if (!e) e = jsOptString(ctx, argv[1], "member", member, "spawnModel.member");
        if (!e) e = jsOptUint32(ctx, argv[1], "layers", look.layers, "spawnModel.layers");
        if (!e) e = jsOptBool(ctx, argv[1], "castShadows", look.castShadows, "spawnModel.castShadows");
        if (!e) e = jsOptBool(ctx, argv[1], "pickable", look.pickable, "spawnModel.pickable");
        if (e) return throwError(ctx, *e);
    }

    const auto location = callerLocation(ctx);
    auto& commands = inst->stepCtx->commands();
    bool charged = true;
    const auto spawn = [&](const std::string& name, const world::Transform& t, std::optional<world::Target> under) {
        charged = charged && chargeCommand(ctx, *inst);
        const auto s = spawnEntity(*inst, name.empty() ? member : member + "/" + name, location);
        commands.setTransform(s.token, t);
        if (under) commands.setParent(s.token, under);
        return s;
    };
    const auto draw = [&](const Spawned& s, std::uint32_t mesh, const std::optional<content::ObjectData>& own, bool hide) {
        auto instance = look;
        if (own) {
            instance.tint = own->tint, instance.params = own->params, instance.layers = own->layers;
            instance.castShadows = own->castShadows && look.castShadows, instance.pickable = own->pickable && look.pickable;
        }
        if (hide) instance.layers = 0;
        instance.mesh = asset->meshes[mesh];
        for (std::size_t i = 0; i < model->meshes[mesh].materials.size(); ++i) instance.materials[i] = asset->materials[model->meshes[mesh].materials[i]];
        commands.add<render::MeshInstance>(s.token, std::move(instance));
    };

    const auto root = spawn({}, place, parent);
    std::vector<Spawned> parts, nodes;  // Scripts move the nodes.
    std::vector<char> hidden;
    for (const auto& part : modelParts(*model)) {
        parts.push_back(spawn(part.name, part.local, (part.parent < 0 ? root : parts[std::size_t(part.parent)]).token));
        const auto& node = model->nodes[std::size_t(part.node)];
        if (part.isNode) {
            nodes.push_back(parts.back());
            hidden.push_back((node.object && !node.object->visible) || (node.parent >= 0 && hidden[std::size_t(node.parent)]));
        }
        if (part.mesh >= 0) draw(parts.back(), std::uint32_t(part.mesh), node.object, hidden.back());
        if (!charged) return JS_EXCEPTION;
    }
    // What the nodes had as objects of a scene, once all of them can be referred to.
    const auto nodeOf = [&](const std::string& key) -> std::optional<EntityHandle> {
        for (std::size_t i = 0; i < nodes.size(); ++i) if (model->nodes[i].key == key) return nodes[i].id;
        return {};
    };
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& own = model->nodes[i].object;
        if (!own) continue;
        const auto& to = nodes[i].token;
        if (own->light && !hidden[i]) commands.add<render::Light>(to, render::Light(*own->light));
        if (own->lens) commands.add<render::Lens>(to, render::Lens(*own->lens));
        if (own->canvas) commands.add<render::Canvas>(to, render::Canvas(*own->canvas));
        for (const auto& c : own->components) {
            const auto desc = inst->componentByName.find(c.name);
            const auto type = inst->host->componentTypes.find(c.name);
            if (desc == inst->componentByName.end() || type == inst->host->componentTypes.end())
                return throwError(ctx, Error{ErrorCode::MissingComponent, model->nodes[i].key + ": " + c.name, "the modules define no such component"});
            charged = charged && chargeCommand(ctx, *inst);
            auto row = componentRow(inst->components[desc->second], c, nodeOf);
            if (auto* err = std::get_if<Error>(&row)) return throwError(ctx, *err);
            commands.addPayload(to, type->second, makeAddTypedPayload(type->second, std::get<std::vector<FieldValue>>(std::move(row))));
        }
    }
    if (!charged) return JS_EXCEPTION;
    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "root", packEntity(ctx, root.id));
    JS_SetPropertyStr(ctx, out, "nodes", array(ctx, nodes, [&](std::size_t i) { return packEntity(ctx, nodes[i].id); }));
    JSValue named = JS_NewObjectProto(ctx, JS_NULL);
    for (std::size_t i = nodes.size(); i-- > 0;)  // The first node with a name wins.
        if (const auto& name = model->nodes[i].name; !name.empty()) JS_SetPropertyStr(ctx, named, name.c_str(), packEntity(ctx, nodes[i].id));
    JS_SetPropertyStr(ctx, out, "named", named);
    return out;
}

JSValue jsAssetHandle(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto key = argc ? assetKeyOf(ctx, argv[0]) : std::string{};
    if (!inst || key.empty())
        return throwError(ctx, Error{ErrorCode::InvalidValue, "asset", "expected an asset key or content node"});
    auto it = inst->uploadedAssets.find(key);
    if (it == inst->uploadedAssets.end())
        return throwError(ctx, noAsset(*inst, key));
    const auto& a = it->second;
    if (magic == 0) return a.meshes.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.meshes.front());
    if (magic == 1) return a.materials.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.materials.front());
    return a.textures.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.textures.front());
}

// ctx.sceneObject(scene, name or id, member?)
JSValue jsSceneObject(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto object = argc ? assetKeyOf(ctx, argv[0]) : std::string{};
    if (object.empty() || (argc > 1 && !JS_IsUndefined(argv[1]) && !JS_IsString(argv[1])))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "sceneObject", "expected what defineScene returned or the name or id of an object, and the member of it as text"});
    if (!inst || !inst->host->services.sceneObject) return JS_UNDEFINED;
    const auto member = argc > 1 && JS_IsString(argv[1]) ? jsReadString(ctx, argv[1]) : std::string{};
    const auto found = inst->host->services.sceneObject(object, member);
    return found ? packEntity(ctx, *found) : JS_UNDEFINED;
}

}  // namespace

void attachModelMethods(JSContext* ctx, JSValue obj) {
    JS_SetPropertyStr(ctx, obj, "mesh", JS_NewCFunctionMagic(ctx, jsAssetHandle, "mesh", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, obj, "material", JS_NewCFunctionMagic(ctx, jsAssetHandle, "material", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, obj, "texture", JS_NewCFunctionMagic(ctx, jsAssetHandle, "texture", 1, JS_CFUNC_generic_magic, 2));
    JS_SetPropertyStr(ctx, obj, "image", JS_NewCFunction(ctx, jsImage, "image", 1));
    JS_SetPropertyStr(ctx, obj, "model", JS_NewCFunction(ctx, jsModel, "model", 1));
    JS_SetPropertyStr(ctx, obj, "spawnModel", JS_NewCFunction(ctx, jsSpawnModel, "spawnModel", 2));
    JS_SetPropertyStr(ctx, obj, "sceneObject", JS_NewCFunction(ctx, jsSceneObject, "sceneObject", 2));
}

}  // namespace haniya::script
