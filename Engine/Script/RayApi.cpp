// ctx.raycast and ctx.raycastAll: rays against the meshes of the running game.
#include "Internal.hpp"
#include <ostream>

namespace haniya::script {
namespace {
Status readVec3(JSContext* ctx, JSValueConst from, JsName key, base::Vec3& to, const std::string& path) {
    float v[3]{};
    JSValue value = jsGetProp(ctx, from, key);
    const bool ok = JS_IsObject(value) && jsReadFloatArray(ctx, value, v, 3);
    JS_FreeValue(ctx, value);
    if (!ok) return Error{ErrorCode::InvalidValue, path + "." + key.text, "expected three numbers"};
    to = {v[0], v[1], v[2]};
    return {};
}

Status readOptions(JSContext* ctx, JSValueConst opts, Instance& inst, render::RayScene::Query& query, std::vector<EntityHandle>& except, const std::string& path) {
    if (JS_IsUndefined(opts)) return {};
    if (!JS_IsObject(opts)) return Error{ErrorCode::InvalidValue, path, "expected options such as { maxDistance: 50 }"};
    JSValue distance = jsGetProp(ctx, opts, "maxDistance");
    double far = 0;
    const bool given = !JS_IsUndefined(distance), number = given && JS_IsNumber(distance) && JS_ToFloat64(ctx, &far, distance) == 0;
    JS_FreeValue(ctx, distance);
    if (given && !(number && far > 0)) return Error{ErrorCode::InvalidValue, path + ".maxDistance", "expected a positive number"};
    if (given) query.far = float(far);
    if (auto e = jsOptUint32(ctx, opts, "layers", query.layers, path + ".layers")) return e;
    if (auto e = jsOptBool(ctx, opts, "backFaces", query.backFaces, path + ".backFaces")) return e;
    if (auto e = jsOptBool(ctx, opts, "pickable", query.pickable, path + ".pickable")) return e;
    JSValue ignore = jsGetProp(ctx, opts, "ignore");
    Status err;
    // One that was destroyed meanwhile is not in the way either.
    const auto add = [&](JSValueConst v, const std::string& at) -> Status {
        auto entity = unpackEntity(ctx, v, inst.host->simulation->world().id(), at);
        if (auto* e = std::get_if<Error>(&entity)) return *e;
        except.push_back(std::get<EntityHandle>(entity));
        return {};
    };
    if (JS_IsArray(ignore)) {
        std::int64_t count = 0;
        JS_GetLength(ctx, ignore, &count);
        for (std::int64_t i = 0; i < count && !err; ++i) {
            JSValue item = JS_GetPropertyUint32(ctx, ignore, std::uint32_t(i));
            err = add(item, path + ".ignore[" + std::to_string(i) + "]");
            JS_FreeValue(ctx, item);
        }
    } else if (!JS_IsUndefined(ignore)) {
        err = add(ignore, path + ".ignore");
    }
    JS_FreeValue(ctx, ignore);
    query.except = except;
    return err;
}

JSValue hitObject(JSContext* ctx, const render::RayScene::Hit& hit) {
    JSValue out = JS_NewObject(ctx);
    const auto list = [&](const char* key, std::initializer_list<float> values) { JS_SetPropertyStr(ctx, out, key, jsNewFloats(ctx, {values.begin(), values.size()})); };
    JS_SetPropertyStr(ctx, out, "entity", packEntity(ctx, hit.entity));
    JS_SetPropertyStr(ctx, out, "distance", JS_NewFloat64(ctx, hit.distance));
    list("point", {hit.point.x, hit.point.y, hit.point.z});
    list("normal", {hit.normal.x, hit.normal.y, hit.normal.z});
    list("uv", {hit.uv.x, hit.uv.y});
    list("weights", {hit.weights[0], hit.weights[1], hit.weights[2]});
    JS_SetPropertyStr(ctx, out, "triangle", JS_NewUint32(ctx, hit.triangle));
    JS_SetPropertyStr(ctx, out, "slot", JS_NewUint32(ctx, hit.slot));
    JS_SetPropertyStr(ctx, out, "mesh", packHandle(ctx, hit.mesh));
    return out;
}

JSValue cast(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int all) {
    auto& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const std::string path = all ? "raycastAll" : "raycast";
    if (!inst.stepCtx) return throwError(ctx, Error{ErrorCode::Locked, path, "outside step"});
    if (!inst.host->services.resources) return throwError(ctx, Error{ErrorCode::Unsupported, path, "this run has no meshes"});
    if (argc < 1 || !JS_IsObject(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, path, "expected a ray: { origin, direction }"});
    render::RayScene::Query query;
    std::vector<EntityHandle> except;
    if (auto e = readVec3(ctx, argv[0], "origin", query.origin, path)) return throwError(ctx, *e);
    if (auto e = readVec3(ctx, argv[0], "direction", query.direction, path)) return throwError(ctx, *e);
    if (const float length = base::length(query.direction); !(length > 0) || !std::isfinite(length))
        return throwError(ctx, Error{ErrorCode::InvalidValue, path + ".direction", "expected a direction with a length"});
    if (auto e = readOptions(ctx, argc > 1 ? argv[1] : JS_UNDEFINED, inst, query, except, path)) return throwError(ctx, *e);
    // Looking counts as reading, like a query for both.
    (void)inst.stepCtx->read<render::MeshInstance>({});
    (void)inst.stepCtx->read<world::Transform>({});
    if (inst.stepCtx->violation()) return throwError(ctx, *inst.stepCtx->violation());
    const auto hits = inst.host->rays.cast(inst.host->simulation->world(), *inst.host->services.resources, query, all != 0);
    if (!all) return hits.empty() ? JS_NULL : hitObject(ctx, hits.front());
    JSValue out = JS_NewArray(ctx);
    for (std::uint32_t i = 0; i < hits.size(); ++i) JS_SetPropertyUint32(ctx, out, i, hitObject(ctx, hits[i]));
    return out;
}
}  // namespace

void attachRays(JSContext* ctx, JSValue obj) {
    JS_SetPropertyStr(ctx, obj, "raycast", JS_NewCFunctionMagic(ctx, cast, "raycast", 2, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, obj, "raycastAll", JS_NewCFunctionMagic(ctx, cast, "raycastAll", 2, JS_CFUNC_generic_magic, 1));
}

void emitRayDts(std::ostream& out) {
    out << R"(  export interface RaycastOptions {
    maxDistance?: number;
    /** Bits: only instances whose layers share one. */ layers?: number;
    /** Also triangles seen from behind. */ backFaces?: boolean;
    /** Only instances with pickable. */ pickable?: boolean;
    /** Entities the ray passes through, with everything below them: whoever casts it, for example. */ ignore?: EntityId | readonly EntityId[];
  }
  /** triangle counts in the indices of the mesh, weights are those of its corners, slot is that of the material. */
  export interface SceneHit extends RayHit { readonly entity: EntityId; readonly mesh: MeshHandle; readonly slot: number; }
)";
}
}  // namespace haniya::script
