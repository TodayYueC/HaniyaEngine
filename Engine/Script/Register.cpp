#include "Internal.hpp"
#include <algorithm>
#include <cmath>

namespace haniya::script {
namespace {

JSValue makeFieldBuilder(JSContext* ctx, FieldKind kind, int argc, JSValueConst* argv) {
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "__kind", JS_NewInt32(ctx, static_cast<int>(kind)));
    JS_SetPropertyStr(ctx, o, "__default", argc > 0 ? JS_DupValue(ctx, argv[0]) : JS_UNDEFINED);
    return o;
}

JSValue jsFieldF32(JSContext* c, JSValueConst, int a, JSValueConst* v) { return makeFieldBuilder(c, FieldKind::F32, a, v); }
JSValue jsFieldF64(JSContext* c, JSValueConst, int a, JSValueConst* v) { return makeFieldBuilder(c, FieldKind::F64, a, v); }
JSValue jsFieldI32(JSContext* c, JSValueConst, int a, JSValueConst* v) { return makeFieldBuilder(c, FieldKind::I32, a, v); }
JSValue jsFieldBool(JSContext* c, JSValueConst, int a, JSValueConst* v) { return makeFieldBuilder(c, FieldKind::Bool, a, v); }
JSValue jsFieldVec2(JSContext* c, JSValueConst, int a, JSValueConst* v) { return makeFieldBuilder(c, FieldKind::Vec2, a, v); }
JSValue jsFieldVec3(JSContext* c, JSValueConst, int a, JSValueConst* v) { return makeFieldBuilder(c, FieldKind::Vec3, a, v); }
JSValue jsFieldVec4(JSContext* c, JSValueConst, int a, JSValueConst* v) { return makeFieldBuilder(c, FieldKind::Vec4, a, v); }
JSValue jsFieldEntity(JSContext* c, JSValueConst, int a, JSValueConst* v) { return makeFieldBuilder(c, FieldKind::Entity, a, v); }
JSValue jsFieldStr(JSContext* c, JSValueConst, int a, JSValueConst* v) { return makeFieldBuilder(c, FieldKind::String, a, v); }

FieldValue defaultForKind(FieldKind kind) {
    switch (kind) {
    case FieldKind::F32: return 0.0f;
    case FieldKind::F64: return 0.0;
    case FieldKind::I32: return std::int32_t{0};
    case FieldKind::Bool: return false;
    case FieldKind::Vec2: return std::array<float, 2>{0, 0};
    case FieldKind::Vec3: return std::array<float, 3>{0, 0, 0};
    case FieldKind::Vec4: return std::array<float, 4>{0, 0, 0, 0};
    case FieldKind::Entity: return std::uint64_t{0};
    case FieldKind::String: return std::string{};
    }
    return 0.0f;
}

JSValue makeCompRef(JSContext* ctx, const std::string& name) {
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "__component", JS_NewStringLen(ctx, name.data(), name.size()));
    JS_SetPropertyStr(ctx, o, "name", JS_NewStringLen(ctx, name.data(), name.size()));
    return o;
}

JSValue jsDefineComponent(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering)
        return throwError(ctx, Error{ErrorCode::Locked, "defineComponent", "components must be defined at module load"});
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsObject(argv[1]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "defineComponent", "expected defineComponent(name, schema)"});
    const std::string name = jsReadString(ctx, argv[0]);
    if (name.empty() || name.starts_with("core."))
        return throwError(ctx, Error{ErrorCode::InvalidValue, name, "invalid component name"});
    if (inst->componentByName.contains(name))
        return throwError(ctx, Error{ErrorCode::DuplicateComponent, name, "component already defined"});

    ComponentDesc desc{name, inst->currentModule, {}};
    JSPropertyEnum* props = nullptr;
    std::uint32_t propCount = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &propCount, argv[1], JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
        return JS_EXCEPTION;
    for (std::uint32_t i = 0; i < propCount; ++i) {
        const char* kstr = JS_AtomToCString(ctx, props[i].atom);
        std::string fname = kstr ? kstr : "";
        if (kstr) JS_FreeCString(ctx, kstr);
        JSValue fval = JS_GetProperty(ctx, argv[1], props[i].atom);
        JSValue kprop = JS_GetPropertyStr(ctx, fval, "__kind");
        JSValue dprop = JS_GetPropertyStr(ctx, fval, "__default");
        std::int32_t ki = -1;
        const bool okKind = JS_IsNumber(kprop) && JS_ToInt32(ctx, &ki, kprop) == 0 && ki >= 0 && ki <= static_cast<int>(FieldKind::String);
        JS_FreeValue(ctx, kprop);
        JS_FreeValue(ctx, fval);
        if (!okKind) {
            JS_FreeValue(ctx, dprop);
            JS_FreePropertyEnum(ctx, props, propCount);
            return throwError(ctx, Error{ErrorCode::InvalidValue, name + "." + fname, "expected field builder"});
        }
        const auto kind = static_cast<FieldKind>(ki);
        FieldValue def = defaultForKind(kind);
        if (!JS_IsUndefined(dprop)) {
            auto parsed = jsToFieldValue(ctx, dprop, kind, inst->host->simulation->world().id(), name + "." + fname);
            JS_FreeValue(ctx, dprop);
            if (auto* err = std::get_if<Error>(&parsed)) {
                JS_FreePropertyEnum(ctx, props, propCount);
                return throwError(ctx, *err);
            }
            def = std::get<FieldValue>(std::move(parsed));
        } else {
            JS_FreeValue(ctx, dprop);
        }
        desc.fields.push_back({std::move(fname), kind, std::move(def)});
    }
    JS_FreePropertyEnum(ctx, props, propCount);
    std::sort(desc.fields.begin(), desc.fields.end(), [](const FieldDesc& a, const FieldDesc& b) { return a.name < b.name; });
    inst->componentByName[name] = inst->components.size();
    inst->components.push_back(std::move(desc));
    return makeCompRef(ctx, name);
}

bool readNameList(JSContext* ctx, JSValueConst obj, const char* prop, std::vector<std::string>& out) {
    JSValue arr = JS_GetPropertyStr(ctx, obj, prop);
    if (JS_IsUndefined(arr) || JS_IsNull(arr)) { JS_FreeValue(ctx, arr); return true; }
    if (!JS_IsArray(arr)) { JS_FreeValue(ctx, arr); return false; }
    std::int64_t len = 0;
    JS_GetLength(ctx, arr, &len);
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue item = JS_GetPropertyUint32(ctx, arr, static_cast<std::uint32_t>(i));
        std::string n = jsCompName(ctx, item);
        JS_FreeValue(ctx, item);
        if (n.empty()) { JS_FreeValue(ctx, arr); return false; }
        out.push_back(std::move(n));
    }
    JS_FreeValue(ctx, arr);
    return true;
}

JSValue jsDefineSystem(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering)
        return throwError(ctx, Error{ErrorCode::Locked, "defineSystem", "systems must be defined at module load"});
    if (argc < 1 || !JS_IsObject(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "defineSystem", "expected system descriptor object"});
    JSValue nProp = JS_GetPropertyStr(ctx, argv[0], "name");
    std::string name = jsReadString(ctx, nProp);
    JS_FreeValue(ctx, nProp);
    if (name.empty()) return throwError(ctx, Error{ErrorCode::InvalidValue, "defineSystem", "system name is required"});
    JSValue runProp = JS_GetPropertyStr(ctx, argv[0], "run");
    if (!JS_IsFunction(ctx, runProp)) {
        JS_FreeValue(ctx, runProp);
        return throwError(ctx, Error{ErrorCode::InvalidValue, name, "system.run must be a function"});
    }
    world::Phase phase = world::Phase::PreGame;
    std::string ps;
    bool hasPhase = false;
    if (auto err = jsOptString(ctx, argv[0], "phase", ps, name + ".phase", &hasPhase)) {
        JS_FreeValue(ctx, runProp);
        return throwError(ctx, *err);
    }
    if (hasPhase) {
        if (ps == "Begin") phase = world::Phase::Begin;
        else if (ps == "PreGame") phase = world::Phase::PreGame;
        else if (ps == "Physics") phase = world::Phase::Physics;
        else if (ps == "PostGame") phase = world::Phase::PostGame;
        else if (ps == "Publish") phase = world::Phase::Publish;
        else {
            JS_FreeValue(ctx, runProp);
            return throwError(ctx, Error{ErrorCode::InvalidValue, name, "unknown phase: " + ps});
        }
    }
    SystemEntry entry;
    entry.desc.name = name;
    entry.desc.module = inst->currentModule;
    entry.desc.phase = phase;
    if (!readNameList(ctx, argv[0], "reads", entry.desc.reads) ||
        !readNameList(ctx, argv[0], "writes", entry.desc.writes) ||
        !readNameList(ctx, argv[0], "after", entry.desc.after) ||
        !readNameList(ctx, argv[0], "before", entry.desc.before)) {
        JS_FreeValue(ctx, runProp);
        return throwError(ctx, Error{ErrorCode::InvalidValue, name, "invalid reads/writes/after/before list"});
    }
    entry.fn = runProp;
    inst->systems.push_back(std::move(entry));
    return JS_UNDEFINED;
}

}  // namespace

Result<FieldValue> jsToFieldValue(JSContext* ctx, JSValueConst val, FieldKind kind, std::uint64_t worldId, std::string_view path) {
    switch (kind) {
    case FieldKind::F32: {
        double d = 0;
        if (!jsReadNumber(ctx, val, d)) return Error{ErrorCode::InvalidValue, std::string(path), "expected finite f32"};
        return FieldValue{static_cast<float>(d)};
    }
    case FieldKind::F64: {
        double d = 0;
        if (!jsReadNumber(ctx, val, d)) return Error{ErrorCode::InvalidValue, std::string(path), "expected finite f64"};
        return FieldValue{d};
    }
    case FieldKind::I32: {
        double d = 0;
        if (!jsReadNumber(ctx, val, d) || std::floor(d) != d ||
            d < static_cast<double>(std::numeric_limits<std::int32_t>::min()) ||
            d > static_cast<double>(std::numeric_limits<std::int32_t>::max()))
            return Error{ErrorCode::InvalidValue, std::string(path), "expected 32-bit signed integer"};
        return FieldValue{static_cast<std::int32_t>(d)};
    }
    case FieldKind::Bool:
        if (!JS_IsBool(val)) return Error{ErrorCode::InvalidValue, std::string(path), "expected boolean"};
        return FieldValue{JS_ToBool(ctx, val) != 0};
    case FieldKind::Vec2: {
        std::array<float, 2> a{};
        if (!jsReadFloatArray(ctx, val, a.data(), 2)) return Error{ErrorCode::InvalidValue, std::string(path), "expected [x, y]"};
        return FieldValue{a};
    }
    case FieldKind::Vec3: {
        std::array<float, 3> a{};
        if (!jsReadFloatArray(ctx, val, a.data(), 3)) return Error{ErrorCode::InvalidValue, std::string(path), "expected [x, y, z]"};
        return FieldValue{a};
    }
    case FieldKind::Vec4: {
        std::array<float, 4> a{};
        if (!jsReadFloatArray(ctx, val, a.data(), 4)) return Error{ErrorCode::InvalidValue, std::string(path), "expected [x, y, z, w]"};
        return FieldValue{a};
    }
    case FieldKind::Entity: {
        auto h = unpackEntity(ctx, val, worldId, path);
        if (auto* err = std::get_if<Error>(&h)) return *err;
        const auto eh = std::get<EntityHandle>(h);
        return FieldValue{eh.valid() ? ((std::uint64_t(eh.generation) << 32) | eh.slot) : 0ull};
    }
    case FieldKind::String:
        if (!JS_IsString(val)) return Error{ErrorCode::InvalidValue, std::string(path), "expected string"};
        return FieldValue{jsReadString(ctx, val)};
    }
    return Error{ErrorCode::InvalidValue, std::string(path), "unknown field kind"};
}

void registerCoreExports(JSContext* ctx, JSModuleDef* mod) {
    for (const char* name : {"defineComponent", "defineSystem", "f32", "f64", "i32", "bool", "vec2", "vec3", "vec4",
                             "entity", "str", "NULL_ENTITY", "Transform", "MeshInstance", "Canvas", "Light", "Lens"})
        JS_AddModuleExport(ctx, mod, name);
}

void attachCoreModule(JSContext* ctx, JSModuleDef* mod, Instance&) {
    JS_SetModuleExport(ctx, mod, "defineComponent", JS_NewCFunction(ctx, jsDefineComponent, "defineComponent", 2));
    JS_SetModuleExport(ctx, mod, "defineSystem", JS_NewCFunction(ctx, jsDefineSystem, "defineSystem", 1));
    JS_SetModuleExport(ctx, mod, "f32", JS_NewCFunction(ctx, jsFieldF32, "f32", 1));
    JS_SetModuleExport(ctx, mod, "f64", JS_NewCFunction(ctx, jsFieldF64, "f64", 1));
    JS_SetModuleExport(ctx, mod, "i32", JS_NewCFunction(ctx, jsFieldI32, "i32", 1));
    JS_SetModuleExport(ctx, mod, "bool", JS_NewCFunction(ctx, jsFieldBool, "bool", 1));
    JS_SetModuleExport(ctx, mod, "vec2", JS_NewCFunction(ctx, jsFieldVec2, "vec2", 1));
    JS_SetModuleExport(ctx, mod, "vec3", JS_NewCFunction(ctx, jsFieldVec3, "vec3", 1));
    JS_SetModuleExport(ctx, mod, "vec4", JS_NewCFunction(ctx, jsFieldVec4, "vec4", 1));
    JS_SetModuleExport(ctx, mod, "entity", JS_NewCFunction(ctx, jsFieldEntity, "entity", 1));
    JS_SetModuleExport(ctx, mod, "str", JS_NewCFunction(ctx, jsFieldStr, "str", 1));
    JS_SetModuleExport(ctx, mod, "NULL_ENTITY", JS_NewBigUint64(ctx, 0));
    JS_SetModuleExport(ctx, mod, "Transform", makeCompRef(ctx, "core.Transform"));
    JS_SetModuleExport(ctx, mod, "MeshInstance", makeCompRef(ctx, "core.MeshInstance"));
    JS_SetModuleExport(ctx, mod, "Canvas", makeCompRef(ctx, "core.Canvas"));
    JS_SetModuleExport(ctx, mod, "Light", makeCompRef(ctx, "core.Light"));
    JS_SetModuleExport(ctx, mod, "Lens", makeCompRef(ctx, "core.Lens"));
}

}  // namespace haniya::script
