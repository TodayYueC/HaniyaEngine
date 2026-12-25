// What ctx.capture and ctx.restore need of the engine; see Lib/State.js.
#include "Internal.hpp"
#include <charconv>
#include <ostream>

namespace haniya::script {
namespace {
Instance& instance(JSContext* ctx) { return *static_cast<Instance*>(JS_GetContextOpaque(ctx)); }

JSValue text(JSContext* ctx, const std::string& s) { return JS_NewStringLen(ctx, s.data(), s.size()); }

// { object, member } of what a scene placed, { member } of what was spawned with one.
JSValue jsPlaceOf(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = instance(ctx);
    auto live = unpackLive(ctx, argv[0], inst, "capture");
    if (auto* err = std::get_if<Error>(&live)) return throwError(ctx, *err);
    JSValue out = JS_NewObject(ctx);
    const auto* origin = world::originOf(inst.stepCtx->view(), std::get<EntityHandle>(live));
    if (!origin) return out;
    if (!origin->object.empty()) JS_SetPropertyStr(ctx, out, "object", text(ctx, origin->object));
    if (!origin->member.empty()) JS_SetPropertyStr(ctx, out, "member", text(ctx, origin->member));
    return out;
}

// Of a component of the modules: the names of all fields, or of those that hold entities. All but the latter is undefined for others.
JSValue jsFields(JSContext* ctx, JSValueConst, int, JSValueConst* argv, int onlyEntities) {
    const auto& inst = instance(ctx);
    const auto name = jsReadString(ctx, argv[0]);
    const auto it = inst.componentByName.find(name);
    if (it == inst.componentByName.end()) {
        if (!inst.stepCtx->view().hasComponentName(name))
            return throwError(ctx, Error{ErrorCode::MissingComponent, name, "unknown component; a state from another version of the game has to be changed to fit before restoring it"});
        return onlyEntities ? JS_NewArray(ctx) : JS_UNDEFINED;
    }
    JSValue out = JS_NewArray(ctx);
    std::uint32_t count = 0;
    for (const auto& field : inst.components[it->second].fields)
        if (!onlyEntities || field.kind == FieldKind::Entity) JS_SetPropertyUint32(ctx, out, count++, text(ctx, field.name));
    return out;
}

template<class T> JSValue sourceOf(JSContext* ctx, const Instance& inst, JSValueConst value, std::vector<T> UploadedAsset::*list) {
    std::uint64_t packed = 0;
    if (auto read = unpackSeed64(ctx, value, "capture"); auto* v = std::get_if<std::uint64_t>(&read)) packed = *v;
    const T handle{std::uint32_t(packed), std::uint32_t(packed >> 32)};
    for (const auto& [key, asset] : inst.uploadedAssets) {
        const auto& all = asset.*list;
        const auto it = std::find(all.begin(), all.end(), handle);
        if (it == all.end()) continue;
        JSValue out = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, out, "asset", text(ctx, key));
        JS_SetPropertyStr(ctx, out, "index", JS_NewInt32(ctx, std::int32_t(it - all.begin())));
        return out;
    }
    return JS_NULL;
}
JSValue jsSourceOf(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    std::int32_t kind = 0;
    JS_ToInt32(ctx, &kind, argv[0]);
    return kind ? sourceOf(ctx, instance(ctx), argv[1], &UploadedAsset::materials) : sourceOf(ctx, instance(ctx), argv[1], &UploadedAsset::meshes);
}

JSValue jsResourceOf(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    const auto& inst = instance(ctx);
    std::int32_t kind = 0, index = -1;
    JS_ToInt32(ctx, &kind, argv[0]);
    JS_ToInt32(ctx, &index, argv[2]);
    const auto key = jsReadString(ctx, argv[1]);
    const auto it = inst.uploadedAssets.find(key);
    const auto pick = [&](const auto& list) {
        if (index >= 0 && std::size_t(index) < list.size()) return packHandle(ctx, list[std::size_t(index)]);
        return throwError(ctx, Error{ErrorCode::MissingInput, key, "has no " + std::string(kind ? "material" : "mesh") + " number " + std::to_string(index) + " any more; change the state to fit before restoring it"});
    };
    if (auto err = notWaiting(inst, key)) return throwError(ctx, *err);
    if (it == inst.uploadedAssets.end()) return throwError(ctx, Error{ErrorCode::MissingInput, key, "there is no such asset any more; change the state to fit before restoring it"});
    return kind ? pick(it->second.materials) : pick(it->second.meshes);
}

JSValue jsRandomState(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    JSValue out = JS_NewObject(ctx);
    for (const auto& [name, random] : instance(ctx).host->simulation->randoms()) {
        const auto state = random.state();
        char hex[52];
        std::snprintf(hex, sizeof hex, "%016llx-%016llx-%016llx", (unsigned long long)state[0], (unsigned long long)state[1], (unsigned long long)state[2]);
        JS_SetPropertyStr(ctx, out, name.c_str(), JS_NewString(ctx, hex));
    }
    return out;
}

JSValue jsSetRandomState(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    std::map<std::string, world::Random, std::less<>> streams;
    auto err = forEachJsOwnProp(ctx, argv[0], "restore.random", [&](const std::string& name, JSValueConst value) -> Status {
        const auto hex = jsReadString(ctx, value);
        std::array<std::uint64_t, 3> state{};
        bool ok = hex.size() == 50;
        for (std::size_t i = 0; ok && i < 3; ++i) {
            const char* from = hex.data() + i * 17;
            const auto [end, ec] = std::from_chars(from, from + 16, state[i], 16);
            ok = ec == std::errc{} && end == from + 16;
        }
        if (!ok) return Error{ErrorCode::InvalidValue, "restore.random." + name, "not what ctx.capture returned"};
        streams.emplace(name, world::Random(state));
        return {};
    });
    if (err) return throwError(ctx, *err);
    instance(ctx).host->simulation->setRandoms(std::move(streams));
    return JS_UNDEFINED;
}
}  // namespace

void attachStateNatives(JSContext* ctx, JSValue native) {
    JS_SetPropertyStr(ctx, native, "placeOf", JS_NewCFunction(ctx, jsPlaceOf, "placeOf", 1));
    JS_SetPropertyStr(ctx, native, "fieldNames", JS_NewCFunctionMagic(ctx, jsFields, "fieldNames", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, native, "entityFields", JS_NewCFunctionMagic(ctx, jsFields, "entityFields", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, native, "sourceOf", JS_NewCFunction(ctx, jsSourceOf, "sourceOf", 2));
    JS_SetPropertyStr(ctx, native, "resourceOf", JS_NewCFunction(ctx, jsResourceOf, "resourceOf", 3));
    JS_SetPropertyStr(ctx, native, "randomState", JS_NewCFunction(ctx, jsRandomState, "randomState", 0));
    JS_SetPropertyStr(ctx, native, "setRandomState", JS_NewCFunction(ctx, jsSetRandomState, "setRandomState", 1));
}

void emitStateDts(std::ostream& out) {
    out << R"(
  /** An entity in a WorldState: its place in the list, or an object of the scene, or none. */
  export type SavedPointer = number | { readonly object?: string; readonly member?: string } | null;
  export interface SavedEntity {
    /** Set for what the scene placed: restoring changes that object. Anything else is spawned anew. */
    object?: string; member?: string;
    parent?: SavedPointer;
    /** By name of the component. Fields that hold entities are SavedPointer; meshes and materials are named by asset. */
    components: Record<string, Record<string, unknown>>;
  }
  /** Plain values, ready for JSON.stringify. Give saves a version of your own and change older ones to fit before restoring them. */
  export interface WorldState {
    components: string[];
    entities: SavedEntity[];
    /** What could not be kept, in words: pointers to entities that were not captured, resources made while the game ran. */
    lost: string[];
    random?: Record<string, string>;
    /** By name of the package. */
    packages?: Record<string, unknown>;
  }
)";
}
}  // namespace haniya::script
