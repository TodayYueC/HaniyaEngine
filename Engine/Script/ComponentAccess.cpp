// ctx.get, ctx.has and ctx.set: one component of one entity as a plain object.
#include "Internal.hpp"

namespace haniya::script {
namespace {

struct Access {
    EntityHandle entity;
    std::string component;
};

// Reads and writes need a committed entity: a pending spawn has no components until the step ends.
Result<Access> resolve(JSContext* ctx, Instance& inst, JSValueConst entity, JSValueConst ref, const char* op, bool write) {
    const std::string path = std::string(op) + ".entity";
    auto target = unpackTarget(ctx, entity, inst, path);
    if (auto* err = std::get_if<Error>(&target)) return *err;
    const auto* handle = std::get_if<EntityHandle>(&std::get<world::Target>(target));
    if (!handle)
        return Error{ErrorCode::StaleHandle, path, std::string(op) + " requires a committed entity, not a pending spawn"};
    Access out{*handle, jsCompName(ctx, ref)};
    auto& step = *inst.stepCtx;
    if (!step.view().hasComponentName(out.component))
        return Error{ErrorCode::MissingComponent, out.component, "unknown component"};
    if (!step.declared(out.component, write))
        return Error{ErrorCode::Undeclared, out.component,
                     write ? "add it to this system's writes" : "add it to this system's reads or writes"};
    if (auto err = step.view().check(*handle, out.component)) return *err;
    return out;
}

JSValue valueToJs(JSContext* ctx, const FieldValue& value, FieldKind kind) {
    const auto floats = [&](const auto& a) {
        JSValue out = JS_NewArray(ctx);
        for (std::size_t i = 0; i < a.size(); ++i) JS_SetPropertyUint32(ctx, out, std::uint32_t(i), JS_NewFloat64(ctx, a[i]));
        return out;
    };
    switch (kind) {
    case FieldKind::F32: return JS_NewFloat64(ctx, std::get<float>(value));
    case FieldKind::F64: return JS_NewFloat64(ctx, std::get<double>(value));
    case FieldKind::I32: return JS_NewInt32(ctx, std::get<std::int32_t>(value));
    case FieldKind::Bool: return JS_NewBool(ctx, std::get<bool>(value));
    case FieldKind::Vec2: return floats(std::get<std::array<float, 2>>(value));
    case FieldKind::Vec3: return floats(std::get<std::array<float, 3>>(value));
    case FieldKind::Vec4: return floats(std::get<std::array<float, 4>>(value));
    case FieldKind::Entity: return JS_NewBigUint64(ctx, std::get<std::uint64_t>(value));
    case FieldKind::String: {
        const auto& s = std::get<std::string>(value);
        return JS_NewStringLen(ctx, s.data(), s.size());
    }
    }
    return JS_UNDEFINED;
}

JSValue jsGet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "get", "outside step"});
    if (argc < 2) return throwError(ctx, Error{ErrorCode::InvalidValue, "get", "expected (entity, component)"});
    auto access = resolve(ctx, *inst, argv[0], argv[1], "get", false);
    if (auto* err = std::get_if<Error>(&access)) return throwError(ctx, *err);
    const auto& [entity, name] = std::get<Access>(access);
    const auto& world = inst->stepCtx->view();
    if (auto core = coreSnapshot(ctx, world, entity, name)) return *core;
    const auto* pool = dynamic_cast<const TypedPool*>(world.pool(*world.typeNamed(name)));
    if (!pool) return throwError(ctx, Error{ErrorCode::Unsupported, name, "component has no script representation"});
    const auto row = pool->rowOf(entity.slot);
    if (!row) return JS_UNDEFINED;
    const auto values = pool->readRow(*row);
    JSValue out = JS_NewObject(ctx);
    for (std::size_t i = 0; i < values.size(); ++i)
        JS_SetPropertyStr(ctx, out, pool->desc().fields[i].name.c_str(), valueToJs(ctx, values[i], pool->desc().fields[i].kind));
    return out;
}

JSValue jsHas(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "has", "outside step"});
    if (argc < 2) return throwError(ctx, Error{ErrorCode::InvalidValue, "has", "expected (entity, component)"});
    auto access = resolve(ctx, *inst, argv[0], argv[1], "has", false);
    if (auto* err = std::get_if<Error>(&access)) return throwError(ctx, *err);
    const auto& [entity, name] = std::get<Access>(access);
    const auto& world = inst->stepCtx->view();
    return JS_NewBool(ctx, world.pool(*world.typeNamed(name))->contains(entity.slot));
}

JSValue jsSet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "set", "outside step"});
    if (argc < 3) return throwError(ctx, Error{ErrorCode::InvalidValue, "set", "expected (entity, component, data)"});
    auto access = resolve(ctx, *inst, argv[0], argv[1], "set", true);
    if (auto* err = std::get_if<Error>(&access)) return throwError(ctx, *err);
    const auto& [entity, name] = std::get<Access>(access);
    if (auto core = trySetCoreComponent(ctx, *inst, entity, name, argv[2])) return *core ? throwError(ctx, **core) : JS_UNDEFINED;
    if (!JS_IsObject(argv[2])) return throwError(ctx, Error{ErrorCode::InvalidValue, name, "expected component data object"});
    auto* pool = dynamic_cast<TypedPool*>(inst->stepCtx->writePool(*inst->stepCtx->view().typeNamed(name)));
    if (!pool) return throwError(ctx, Error{ErrorCode::Unsupported, name, "component has no script representation"});
    const auto row = pool->rowOf(entity.slot);
    if (!row) return throwError(ctx, Error{ErrorCode::MissingComponent, name, "entity does not have this component"});
    auto values = pool->readRow(*row);
    const auto& fields = pool->desc().fields;
    if (auto err = forEachJsOwnProp(ctx, argv[2], name, [&](const std::string& key, JSValueConst value) -> Status {
            for (std::size_t i = 0; i < fields.size(); ++i) {
                if (fields[i].name != key) continue;
                if (JS_IsUndefined(value)) return {};
                auto parsed = jsToFieldValue(ctx, value, fields[i].kind, inst->host->simulation->world().id(), name + "." + key);
                if (auto* e = std::get_if<Error>(&parsed)) return *e;
                values[i] = std::get<FieldValue>(std::move(parsed));
                return {};
            }
            return Error{ErrorCode::InvalidValue, name + "." + key, "component has no such field"};
        }))
        return throwError(ctx, *err);
    pool->writeRow(*row, values);
    return JS_UNDEFINED;
}

}  // namespace

void attachComponentAccess(JSContext* ctx, JSValue obj) {
    JS_SetPropertyStr(ctx, obj, "get", JS_NewCFunction(ctx, jsGet, "get", 2));
    JS_SetPropertyStr(ctx, obj, "has", JS_NewCFunction(ctx, jsHas, "has", 2));
    JS_SetPropertyStr(ctx, obj, "set", JS_NewCFunction(ctx, jsSet, "set", 3));
}

}  // namespace haniya::script
