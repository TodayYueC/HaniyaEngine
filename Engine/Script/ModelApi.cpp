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

void modelRig(JSContext* ctx, const content::ModelAsset& model, JSValue out) {
    JS_SetPropertyStr(ctx, out, "joints", array(ctx, model.rig.joints, [&](std::size_t i) {
        const auto& j = model.rig.joints[i];
        JSValue joint = JS_NewObject(ctx);
        put(ctx, joint, "name", j.name);
        JS_SetPropertyStr(ctx, joint, "parent", JS_NewInt32(ctx, j.parent));
        JS_SetPropertyStr(ctx, joint, "position", numbers(ctx, {j.rest.position.x, j.rest.position.y, j.rest.position.z}));
        JS_SetPropertyStr(ctx, joint, "rotation", numbers(ctx, {j.rest.rotation.x, j.rest.rotation.y, j.rest.rotation.z, j.rest.rotation.w}));
        JS_SetPropertyStr(ctx, joint, "scale", numbers(ctx, {j.rest.scale.x, j.rest.scale.y, j.rest.scale.z}));
        return joint;
    }));
    JS_SetPropertyStr(ctx, out, "morphs", array(ctx, model.rig.morphs, [&](std::size_t i) {
        JSValue morph = JS_NewObject(ctx);
        put(ctx, morph, "name", model.rig.morphs[i]);
        JS_SetPropertyStr(ctx, morph, "rest", JS_NewFloat64(ctx, double(model.rig.morphRest[i])));
        return morph;
    }));
    JS_SetPropertyStr(ctx, out, "clips", array(ctx, model.clips, [&](std::size_t i) {
        JSValue clip = JS_NewObject(ctx);
        put(ctx, clip, "name", model.clips[i].name);
        JS_SetPropertyStr(ctx, clip, "seconds", JS_NewFloat64(ctx, double(model.clips[i].seconds)));
        return clip;
    }));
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
    modelRig(ctx, *model, out);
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
