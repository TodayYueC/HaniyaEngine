// ctx.spawnModel: a model or a scene as entities of the game, made by commands like any others.
#include "Internal.hpp"
#include <haniya/script/ModelParts.hpp>
#include <unordered_set>

namespace haniya::script {
namespace {
struct Options {
    std::string member;  // What the entities are called, in front of their own names.
    world::Transform place{};
    std::optional<world::Target> parent{};
    render::MeshInstance look{};
};
Result<Options> readOptions(JSContext* ctx, Instance& inst, JSValueConst v, const std::string& key) {
    Options out{key};
    if (JS_IsUndefined(v)) return out;
    if (!JS_IsObject(v)) return Error{ErrorCode::InvalidValue, "spawnModel", "expected options object"};
    auto parsed = parseTransformJs(ctx, v);
    if (auto* err = std::get_if<Error>(&parsed)) return *err;
    out.place = std::get<world::Transform>(parsed);
    JSValue p = JS_GetPropertyStr(ctx, v, "parent");
    Status e;
    if (!JS_IsUndefined(p) && !JS_IsNull(p)) {
        auto target = unpackTarget(ctx, p, inst, "spawnModel.parent");
        if (auto* err = std::get_if<Error>(&target)) e = *err;
        else out.parent = std::get<world::Target>(target);
    }
    JS_FreeValue(ctx, p);
    if (!e) e = jsOptString(ctx, v, "member", out.member, "spawnModel.member");
    if (!e) e = jsOptUint32(ctx, v, "layers", out.look.layers, "spawnModel.layers");
    if (!e) e = jsOptBool(ctx, v, "castShadows", out.look.castShadows, "spawnModel.castShadows");
    if (!e) e = jsOptBool(ctx, v, "pickable", out.look.pickable, "spawnModel.pickable");
    if (e) return *e;
    return out;
}

// Spawns entities one after the other as long as the step may.
class Spawner {
public:
    Spawner(JSContext* ctx, Instance& inst, const Options& options) : ctx_(ctx), inst_(inst), options_(options), location_(callerLocation(ctx)) {}
    Spawned operator()(const std::string& name, const world::Transform& t, std::optional<world::Target> under) {
        charge();
        const auto s = spawnEntity(inst_, name.empty() ? options_.member : options_.member + "/" + name, location_);
        auto& commands = inst_.stepCtx->commands();
        commands.setTransform(s.token, t);
        if (under) commands.setParent(s.token, under);
        return s;
    }
    Status give(const Spawned& to, const content::SceneComponent& c, const std::string& owner, const std::function<std::optional<EntityHandle>(const std::string&)>& find) {
        const auto desc = inst_.componentByName.find(c.name);
        const auto type = inst_.host->componentTypes.find(c.name);
        if (desc == inst_.componentByName.end() || type == inst_.host->componentTypes.end())
            return Error{ErrorCode::MissingComponent, owner + ": " + c.name, "the modules define no such component"};
        charge();
        auto row = componentRow(inst_.components[desc->second], c, find);
        if (auto* err = std::get_if<Error>(&row)) return Error{err->code, owner + ": " + err->path, err->message};
        inst_.stepCtx->commands().addPayload(to.token, type->second, makeAddTypedPayload(type->second, std::get<std::vector<FieldValue>>(std::move(row))));
        return {};
    }
    bool charged() const { return charged_; }

private:
    void charge() { charged_ = charged_ && chargeCommand(ctx_, inst_); }
    JSContext* ctx_;
    Instance& inst_;
    const Options& options_;
    std::string location_;
    bool charged_ = true;
};

JSValue result(JSContext* ctx, const Spawned& root, const std::vector<Spawned>& nodes, const std::function<const std::string&(std::size_t)>& nameOf) {
    JSValue out = JS_NewObject(ctx), all = JS_NewArray(ctx), named = JS_NewObjectProto(ctx, JS_NULL);
    JS_SetPropertyStr(ctx, out, "root", packEntity(ctx, root.id));
    for (std::size_t i = 0; i < nodes.size(); ++i) JS_SetPropertyUint32(ctx, all, std::uint32_t(i), packEntity(ctx, nodes[i].id));
    std::unordered_set<std::string_view> seen;  // The first with a name wins.
    for (std::size_t i = 0; i < nodes.size(); ++i)
        if (const auto& name = nameOf(i); !name.empty() && seen.insert(name).second) JS_SetPropertyStr(ctx, named, name.c_str(), packEntity(ctx, nodes[i].id));
    JS_SetPropertyStr(ctx, out, "nodes", all);
    JS_SetPropertyStr(ctx, out, "named", named);
    return out;
}

JSValue spawnScene(JSContext* ctx, Instance& inst, const std::string& key, const Options& options) {
    if (!inst.host->services.sceneParts) return throwError(ctx, Error{ErrorCode::Unsupported, key, "nothing places scenes here"});
    auto found = inst.host->services.sceneParts(key);
    if (auto* err = std::get_if<Error>(&found)) return throwError(ctx, *err);
    const auto parts = std::get<0>(std::move(found));
    Spawner spawn(ctx, inst, options);
    auto& commands = inst.stepCtx->commands();
    std::vector<Spawned> made, moving;
    std::vector<std::size_t> which;
    std::unordered_map<std::string_view, std::size_t> byName;
    const render::MeshInstance plain;
    for (std::size_t i = 0; i < parts->size(); ++i) {
        const auto& part = (*parts)[i];
        made.push_back(i ? spawn(part.member, part.local, made[std::size_t(part.parent)].token) : spawn({}, options.place, options.parent));
        if (!spawn.charged()) return JS_EXCEPTION;
        const auto& to = made.back().token;
        byName.emplace(part.member, i);
        if (i && part.moves) moving.push_back(made.back()), which.push_back(i);
        if (part.mesh) {
            auto mesh = *part.mesh;
            if (options.look.layers != plain.layers && !part.hidden) mesh.layers = options.look.layers;
            mesh.castShadows = mesh.castShadows && options.look.castShadows, mesh.pickable = mesh.pickable && options.look.pickable;
            commands.add<render::MeshInstance>(to, std::move(mesh));
        }
        if (part.light) commands.add<render::Light>(to, render::Light(*part.light));
        if (part.lens) commands.add<render::Lens>(to, render::Lens(*part.lens));
        if (part.canvas) commands.add<render::Canvas>(to, render::Canvas(*part.canvas));
        if (part.bone) commands.add<render::Bone>(to, render::Bone(*part.bone));
    }
    const auto member = [&](const std::string& name) -> std::optional<EntityHandle> {
        const auto it = byName.find(name);
        return it == byName.end() ? std::nullopt : std::optional{made[it->second].id};
    };
    for (std::size_t i = 0; i < parts->size(); ++i)
        for (const auto& c : (*parts)[i].components)
            if (auto err = spawn.give(made[i], c, (*parts)[i].member, member)) return throwError(ctx, *err);
    if (!spawn.charged()) return JS_EXCEPTION;
    return result(ctx, made.front(), moving, [&](std::size_t i) -> const std::string& { return (*parts)[which[i]].member; });
}
}  // namespace

JSValue jsSpawnModel(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "spawnModel", "outside step"});
    const auto key = argc ? assetKeyOf(ctx, argv[0]) : std::string{};
    if (key.empty()) return throwError(ctx, Error{ErrorCode::InvalidValue, "spawnModel", "expected an asset key or what asset.model or defineScene returned"});
    const auto uploaded = inst->uploadedAssets.find(key);
    const auto product = inst->contentGraph ? inst->contentGraph->products().find(key) : decltype(inst->contentGraph->products().end()){};
    if (!inst->contentGraph || product == inst->contentGraph->products().end() || product->second.internal) return throwError(ctx, noAsset(*inst, key));
    auto read = readOptions(ctx, *inst, argc > 1 ? argv[1] : JS_UNDEFINED, key);
    if (auto* err = std::get_if<Error>(&read)) return throwError(ctx, *err);
    const auto& options = std::get<Options>(read);
    const auto& value = *product->second.value;
    if (content::valueKind(value) == "scene") return spawnScene(ctx, *inst, key, options);
    const auto* model = std::get_if<content::ModelAsset>(&value);
    if (!model) return throwError(ctx, Error{ErrorCode::InvalidValue, key, "is " + std::string(content::valueKind(value)) + " content, not a model or a scene"});
    const auto* asset = &uploaded->second;
    const auto& look = options.look;
    Spawner spawn(ctx, *inst, options);
    auto& commands = inst->stepCtx->commands();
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

    const auto root = spawn({}, options.place, options.parent);
    std::vector<Spawned> parts, nodes;  // Scripts move the nodes.
    std::vector<char> hidden;
    for (const auto& part : modelParts(*model)) {
        parts.push_back(spawn(part.name, part.local, (part.parent < 0 ? root : parts[std::size_t(part.parent)]).token));
        const auto& node = model->nodes[std::size_t(part.node)];
        if (part.isNode) {
            nodes.push_back(parts.back());
            hidden.push_back((node.object && !node.object->visible) || (node.parent >= 0 && hidden[std::size_t(node.parent)]));
        }
        if (part.joint >= 0) commands.add<render::Bone>(parts.back().token, render::Bone{part.joint});
        if (part.mesh >= 0) draw(parts.back(), std::uint32_t(part.mesh), node.object, hidden.back());
        if (!spawn.charged()) return JS_EXCEPTION;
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
        for (const auto& c : own->components)
            if (auto err = spawn.give(nodes[i], c, model->nodes[i].key, nodeOf)) return throwError(ctx, *err);
    }
    if (!spawn.charged()) return JS_EXCEPTION;
    return result(ctx, root, nodes, [&](std::size_t i) -> const std::string& { return model->nodes[i].name; });
}
}  // namespace haniya::script
