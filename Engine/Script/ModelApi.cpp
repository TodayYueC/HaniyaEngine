// ctx.model and ctx.spawnModel: content models, imported or generated, as entities.
#include "Internal.hpp"
#include <cmath>

namespace haniya::script {
namespace {
using base::Vec3;

struct Loaded {
    const content::ModelAsset* model{};
    const UploadedAsset* asset{};
    std::string key;
};

Result<Loaded> modelNamed(JSContext* ctx, Instance& inst, JSValueConst v, const char* op) {
    Loaded out;
    out.key = assetKeyOf(ctx, v);
    if (out.key.empty()) return Error{ErrorCode::InvalidValue, op, "expected an asset key or what asset.model returned"};
    const auto uploaded = inst.uploadedAssets.find(out.key);
    if (uploaded == inst.uploadedAssets.end()) return Error{ErrorCode::MissingInput, out.key, "content asset not found"};
    const auto& product = inst.contentGraph->products().at(out.key);
    out.asset = &uploaded->second;
    out.model = std::get_if<content::ModelAsset>(product.value.get());
    if (!out.model)
        return Error{ErrorCode::InvalidValue, out.key, "is " + std::string(content::valueKind(*product.value)) + " content, not a model"};
    return out;
}

// A transform holds rotation and scale, but not the shear a parent's uneven scale can leave in a
// matrix. Any matrix is rotation * scale * rotation, which two nested entities can hold.
struct Pose {
    world::Transform outer;
    std::optional<world::Transform> inner;
};

world::Transform turned(const std::array<Vec3, 3>& columns) {
    return world::Transform::decompose({columns, {}}).value_or(world::Transform{});
}

Pose poseOf(const base::Affine& m) {
    if (auto simple = world::Transform::decompose(m)) return {*simple, {}};
    // One-sided Jacobi: turn columns against each other until all are perpendicular.
    std::array<Vec3, 3> a = m.axis, v{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    for (int sweep = 0; sweep < 32; ++sweep)
        for (const auto& [p, q] : {std::pair{0, 1}, std::pair{0, 2}, std::pair{1, 2}}) {
            const double x = dot(a[p], a[p]), y = dot(a[q], a[q]), z = dot(a[p], a[q]);
            if (std::abs(z) <= 1e-9 * std::sqrt(x * y)) continue;
            const double angle = .5 * std::atan2(2 * z, x - y);
            const float c = float(std::cos(angle)), s = float(std::sin(angle));
            for (auto* set : {&a, &v}) {
                const auto first = (*set)[p], second = (*set)[q];
                (*set)[p] = first * c + second * s;
                (*set)[q] = second * c - first * s;
            }
        }
    Pose pose;
    std::array<float, 3> size{length(a[0]), length(a[1]), length(a[2])};
    const float most = std::max({size[0], size[1], size[2]});
    // Directions a flattened model has lost can point anywhere perpendicular to the others.
    std::array<bool, 3> known{};
    for (int i = 0; i < 3; ++i)
        if ((known[i] = size[i] > most * 1e-6f)) a[i] = a[i] * (1 / size[i]);
        else size[i] = 0;
    for (int i = 0; i < 3; ++i) {
        if (known[i]) continue;
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        if (known[j] && known[k]) a[i] = cross(a[j], a[k]);
        else {
            const int other = known[j] ? j : known[k] ? k : -1;
            if (other < 0) a[i] = {i == 0 ? 1.f : 0.f, i == 1 ? 1.f : 0.f, i == 2 ? 1.f : 0.f};
            else {
                const auto n = a[other];
                const auto side = cross(n, std::abs(n.x) < .9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
                a[i] = side * (1 / length(side));
            }
        }
        known[i] = true;
    }
    if (dot(a[0], cross(a[1], a[2])) < 0) {
        a[0] = -a[0];
        size[0] = -size[0];
    }
    // v holds a pure rotation: it started as one and was only turned.
    pose.outer = turned(a);
    pose.outer.position = m.origin;
    pose.outer.scale = {size[0], size[1], size[2]};
    pose.inner = turned({Vec3{v[0].x, v[1].x, v[2].x}, Vec3{v[0].y, v[1].y, v[2].y}, Vec3{v[0].z, v[1].z, v[2].z}});
    return pose;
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

JSValue jsModel(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto found = modelNamed(ctx, *inst, argc ? argv[0] : JS_UNDEFINED, "model");
    if (auto* err = std::get_if<Error>(&found)) return throwError(ctx, *err);
    const auto& [model, asset, key] = std::get<Loaded>(found);
    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "nodes", array(ctx, model->nodes, [&](std::size_t i) {
        const auto& n = model->nodes[i];
        JSValue node = JS_NewObject(ctx);
        put(ctx, node, "key", n.key);
        put(ctx, node, "name", n.name);
        JS_SetPropertyStr(ctx, node, "parent", JS_NewInt32(ctx, n.parent));
        const auto& a = n.local;
        JS_SetPropertyStr(ctx, node, "matrix", numbers(ctx, {a.axis[0].x, a.axis[0].y, a.axis[0].z, 0, a.axis[1].x, a.axis[1].y, a.axis[1].z, 0,
                                                             a.axis[2].x, a.axis[2].y, a.axis[2].z, 0, a.origin.x, a.origin.y, a.origin.z, 1}));
        JS_SetPropertyStr(ctx, node, "meshes", array(ctx, n.meshes, [&](std::size_t k) { return JS_NewUint32(ctx, n.meshes[k]); }));
        return node;
    }));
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
    const auto& b = model->facts.bounds;
    JSValue bounds = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, bounds, "min", numbers(ctx, {b.low.x, b.low.y, b.low.z}));
    JS_SetPropertyStr(ctx, bounds, "max", numbers(ctx, {b.high.x, b.high.y, b.high.z}));
    JS_SetPropertyStr(ctx, out, "bounds", bounds);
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
    struct Spawned {
        world::Pending token;
        std::int64_t id;
    };
    auto& commands = inst->stepCtx->commands();
    bool charged = true;
    const auto spawn = [&](const std::string& name, const world::Transform& t, std::optional<world::Target> under) {
        charged = charged && chargeCommand(ctx, *inst);
        const Spawned s{spawnEntity(*inst, name.empty() ? member : member + "/" + name, location), inst->nextPendingToken - 1};
        commands.setTransform(s.token, t);
        if (under) commands.setParent(s.token, under);
        return s;
    };
    const auto draw = [&](const Spawned& s, std::uint32_t mesh) {
        auto instance = look;
        instance.mesh = asset->meshes[mesh];
        for (std::size_t i = 0; i < model->meshes[mesh].materials.size(); ++i) instance.materials[i] = asset->materials[model->meshes[mesh].materials[i]];
        commands.add<render::MeshInstance>(s.token, std::move(instance));
    };

    const auto root = spawn({}, place, parent);
    std::vector<Spawned> nodes;    // What scripts move.
    std::vector<Spawned> insides;  // What children and meshes hang on; differs only for sheared nodes.
    for (const auto& n : model->nodes) {
        const auto pose = poseOf(n.local);
        nodes.push_back(spawn(n.key, pose.outer, (n.parent < 0 ? root : insides[std::size_t(n.parent)]).token));
        insides.push_back(pose.inner ? spawn(n.key + "/shear", *pose.inner, nodes.back().token) : nodes.back());
        if (n.meshes.size() == 1) draw(insides.back(), n.meshes[0]);
        else for (const auto mesh : n.meshes) draw(spawn(n.key + "/" + model->meshes[mesh].key, {}, insides.back().token), mesh);
        if (!charged) return JS_EXCEPTION;
    }
    if (!charged) return JS_EXCEPTION;
    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "root", packPending(ctx, root.id));
    JS_SetPropertyStr(ctx, out, "nodes", array(ctx, nodes, [&](std::size_t i) { return packPending(ctx, nodes[i].id); }));
    JSValue named = JS_NewObjectProto(ctx, JS_NULL);
    for (std::size_t i = nodes.size(); i-- > 0;)  // The first node with a name wins.
        if (const auto& name = model->nodes[i].name; !name.empty()) JS_SetPropertyStr(ctx, named, name.c_str(), packPending(ctx, nodes[i].id));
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
        return throwError(ctx, Error{ErrorCode::MissingInput, key, "content asset not found"});
    const auto& a = it->second;
    if (magic == 0) return a.meshes.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.meshes.front());
    if (magic == 1) return a.materials.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.materials.front());
    return a.textures.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.textures.front());
}

}  // namespace

void attachModelMethods(JSContext* ctx, JSValue obj) {
    JS_SetPropertyStr(ctx, obj, "mesh", JS_NewCFunctionMagic(ctx, jsAssetHandle, "mesh", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, obj, "material", JS_NewCFunctionMagic(ctx, jsAssetHandle, "material", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, obj, "texture", JS_NewCFunctionMagic(ctx, jsAssetHandle, "texture", 1, JS_CFUNC_generic_magic, 2));
    JS_SetPropertyStr(ctx, obj, "model", JS_NewCFunction(ctx, jsModel, "model", 1));
    JS_SetPropertyStr(ctx, obj, "spawnModel", JS_NewCFunction(ctx, jsSpawnModel, "spawnModel", 2));
}

}  // namespace haniya::script
