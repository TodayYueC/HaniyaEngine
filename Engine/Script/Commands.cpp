#include "Internal.hpp"
#include <cmath>

namespace haniya::script {
Spawned spawnEntity(Instance& inst, std::string member, std::string location) {
    auto& commands = inst.stepCtx->commands();
    const auto token = commands.spawn();
    const auto id = inst.host->simulation->world().upcoming(token.index);
    inst.spawned.emplace(std::uint64_t(id.generation) << 32 | id.slot, token);
    if (inst.stepCtx->view().hasComponentName("core.Origin")) {
        world::Origin origin;
        origin.module = inst.activeModule;
        origin.system = inst.activeSystem;
        origin.location = std::move(location);
        origin.tick = inst.stepCtx->tick();
        origin.member = std::move(member);
        commands.add<world::Origin>(token, std::move(origin));
    }
    return {token, id};
}

namespace {

JSValue jsSpawn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "spawn", "outside step"});
    if (!chargeCommand(ctx, *inst)) return JS_EXCEPTION;
    std::string member;
    if (argc > 0 && !JS_IsUndefined(argv[0])) {
        if (!JS_IsObject(argv[0]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, "spawn", "expected options object"});
        JSValue m = JS_GetPropertyStr(ctx, argv[0], "member");
        if (JS_IsString(m)) {
            member = jsReadString(ctx, m);
        } else if (JS_IsArray(m)) {
            std::int64_t len = 0;
            JS_GetLength(ctx, m, &len);
            for (std::int64_t i = 0; i < len; ++i) {
                JSValue seg = JS_GetPropertyUint32(ctx, m, static_cast<std::uint32_t>(i));
                if (!JS_IsString(seg)) {
                    JS_FreeValue(ctx, seg);
                    JS_FreeValue(ctx, m);
                    return throwError(ctx, Error{ErrorCode::InvalidValue, "spawn.member", "expected string array"});
                }
                if (i) member += '/';
                member += jsReadString(ctx, seg);
                JS_FreeValue(ctx, seg);
            }
        } else if (!JS_IsUndefined(m)) {
            JS_FreeValue(ctx, m);
            return throwError(ctx, Error{ErrorCode::InvalidValue, "spawn.member", "expected string or string[]"});
        }
        JS_FreeValue(ctx, m);
    }
    return packEntity(ctx, spawnEntity(*inst, std::move(member), callerLocation(ctx)).id);
}

JSValue jsDestroy(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "destroy", "outside step"});
    if (argc < 1) return throwError(ctx, Error{ErrorCode::InvalidValue, "destroy", "expected EntityId"});
    if (!chargeCommand(ctx, *inst)) return JS_EXCEPTION;
    auto target = unpackTarget(ctx, argv[0], *inst, "destroy");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    inst->stepCtx->commands().destroy(std::get<world::Target>(target));
    return JS_UNDEFINED;
}

JSValue jsSetTransform(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "setTransform", "outside step"});
    if (argc < 2) return throwError(ctx, Error{ErrorCode::InvalidValue, "setTransform", "expected (entity, transform)"});
    if (!chargeCommand(ctx, *inst)) return JS_EXCEPTION;
    auto target = unpackTarget(ctx, argv[0], *inst, "setTransform");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    auto tr = parseTransformJs(ctx, argv[1]);
    if (auto* err = std::get_if<Error>(&tr)) return throwError(ctx, *err);
    inst->stepCtx->commands().setTransform(std::get<world::Target>(target), std::get<world::Transform>(tr));
    return JS_UNDEFINED;
}

JSValue jsSetParent(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "setParent", "outside step"});
    if (argc < 2) return throwError(ctx, Error{ErrorCode::InvalidValue, "setParent", "expected (child, parent)"});
    if (!chargeCommand(ctx, *inst)) return JS_EXCEPTION;
    auto child = unpackTarget(ctx, argv[0], *inst, "setParent.child");
    if (auto* err = std::get_if<Error>(&child)) return throwError(ctx, *err);
    std::optional<world::Target> parent;
    if (!JS_IsNull(argv[1]) && !JS_IsUndefined(argv[1])) {
        auto p = unpackTarget(ctx, argv[1], *inst, "setParent.parent");
        if (auto* err = std::get_if<Error>(&p)) return throwError(ctx, *err);
        parent = std::get<world::Target>(p);
    }
    inst->stepCtx->commands().setParent(std::get<world::Target>(child), parent);
    return JS_UNDEFINED;
}

JSValue jsAdd(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "add", "outside step"});
    if (argc < 2) return throwError(ctx, Error{ErrorCode::InvalidValue, "add", "expected (entity, component, data?)"});
    if (!chargeCommand(ctx, *inst)) return JS_EXCEPTION;
    auto target = unpackTarget(ctx, argv[0], *inst, "add.entity");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    const std::string name = jsCompName(ctx, argv[1]);
    JSValue data = argc >= 3 ? argv[2] : JS_UNDEFINED;
    auto& cmds = inst->stepCtx->commands();
    const auto tgt = std::get<world::Target>(target);

    if (auto core = tryAddCoreComponent(ctx, *inst, cmds, tgt, name, data)) {
        if (*core) return throwError(ctx, **core);
        return JS_UNDEFINED;
    }

    auto cit = inst->componentByName.find(name);
    auto tit = inst->host->componentTypes.find(name);
    if (cit == inst->componentByName.end() || tit == inst->host->componentTypes.end())
        return throwError(ctx, Error{ErrorCode::MissingComponent, name, "unknown component"});
    if (!JS_IsUndefined(data) && !JS_IsObject(data))
        return throwError(ctx, Error{ErrorCode::InvalidValue, name, "expected component data object"});
    const auto& desc = inst->components[cit->second];
    std::vector<FieldValue> vals;
    vals.reserve(desc.fields.size());
    for (const auto& f : desc.fields) {
        FieldValue fv = f.fallback;
        if (JS_IsObject(data)) {
            JSValue prop = JS_GetPropertyStr(ctx, data, f.name.c_str());
            if (!JS_IsUndefined(prop)) {
                auto parsed = jsToFieldValue(ctx, prop, f.kind, inst->host->simulation->world().id(), name + "." + f.name);
                JS_FreeValue(ctx, prop);
                if (auto* err = std::get_if<Error>(&parsed)) return throwError(ctx, *err);
                fv = std::get<FieldValue>(std::move(parsed));
            } else JS_FreeValue(ctx, prop);
        }
        vals.push_back(std::move(fv));
    }
    cmds.addPayload(tgt, tit->second, makeAddTypedPayload(tit->second, std::move(vals)));
    return JS_UNDEFINED;
}

JSValue jsRemove(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "remove", "outside step"});
    if (argc < 2) return throwError(ctx, Error{ErrorCode::InvalidValue, "remove", "expected (entity, component)"});
    if (!chargeCommand(ctx, *inst)) return JS_EXCEPTION;
    auto target = unpackTarget(ctx, argv[0], *inst, "remove.entity");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    const std::string name = jsCompName(ctx, argv[1]);
    const auto tgt = std::get<world::Target>(target);
    if (tryRemoveCoreComponent(inst->stepCtx->commands(), tgt, name)) return JS_UNDEFINED;
    auto tit = inst->host->componentTypes.find(name);
    if (tit == inst->host->componentTypes.end())
        return throwError(ctx, Error{ErrorCode::MissingComponent, name, "unknown component"});
    inst->stepCtx->commands().removePayload(tgt, tit->second, makeRemoveTypedPayload(tit->second));
    return JS_UNDEFINED;
}

JSValue jsParent(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "parent", "outside step"});
    if (argc < 1) return throwError(ctx, Error{ErrorCode::InvalidValue, "parent", "expected EntityId"});
    auto h = unpackLive(ctx, argv[0], *inst, "parent");
    if (auto* err = std::get_if<Error>(&h)) return throwError(ctx, *err);
    auto p = inst->stepCtx->parent(std::get<EntityHandle>(h));
    if (inst->stepCtx->violation()) return throwError(ctx, *inst->stepCtx->violation());
    return p ? packEntity(ctx, *p) : JS_NULL;
}

JSValue jsWorldMatrix(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "worldMatrix", "outside step"});
    auto h = unpackLive(ctx, argc ? argv[0] : JS_UNDEFINED, *inst, "worldMatrix");
    if (auto* err = std::get_if<Error>(&h)) return throwError(ctx, *err);
    auto world = inst->stepCtx->worldTransform(std::get<EntityHandle>(h));
    if (auto* err = std::get_if<Error>(&world)) return throwError(ctx, *err);
    const auto& m = std::get<world::Affine>(world);
    JSValue out = JS_NewArray(ctx);
    for (std::uint32_t i = 0; i < 4; ++i) {
        const auto& column = i < 3 ? m.axis[i] : m.origin;
        const double all[4]{column.x, column.y, column.z, i == 3 ? 1. : 0.};
        for (std::uint32_t k = 0; k < 4; ++k) JS_SetPropertyUint32(ctx, out, i * 4 + k, JS_NewFloat64(ctx, all[k]));
    }
    return out;
}

JSValue jsChildren(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "children", "outside step"});
    if (argc < 1) return throwError(ctx, Error{ErrorCode::InvalidValue, "children", "expected EntityId"});
    auto h = unpackLive(ctx, argv[0], *inst, "children");
    if (auto* err = std::get_if<Error>(&h)) return throwError(ctx, *err);
    auto list = inst->stepCtx->children(std::get<EntityHandle>(h));
    if (inst->stepCtx->violation()) return throwError(ctx, *inst->stepCtx->violation());
    JSValue arr = JS_NewArray(ctx);
    for (std::size_t i = 0; i < list.size(); ++i)
        JS_SetPropertyUint32(ctx, arr, static_cast<std::uint32_t>(i), packEntity(ctx, list[i]));
    return arr;
}

JSValue jsAlive(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "alive", "outside step"});
    if (argc < 1) return throwError(ctx, Error{ErrorCode::InvalidValue, "alive", "expected EntityId"});
    auto h = unpackEntity(ctx, argv[0], inst->host->simulation->world().id(), "alive");
    if (auto* err = std::get_if<Error>(&h)) return throwError(ctx, *err);
    const auto handle = std::get<EntityHandle>(h);
    return JS_NewBool(ctx, inst->stepCtx->alive(handle) || inst->spawned.contains(std::uint64_t(handle.generation) << 32 | handle.slot));
}

JSValue jsRandom(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "random", "outside step"});
    std::string stream;
    if (argc > 0 && !JS_IsUndefined(argv[0])) {
        if (!JS_IsString(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, "random", "expected stream name string"});
        stream = jsReadString(ctx, argv[0]);
    }
    return JS_NewFloat64(ctx, inst->stepCtx->random(stream).uniform());
}

JSValue jsMetric(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || argc < 2 || !JS_IsString(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, "metric", "expected (name, number)"});
    double v = 0;
    if (!jsReadNumber(ctx, argv[1], v)) return throwError(ctx, Error{ErrorCode::InvalidValue, "metric", "metric value must be finite"});
    inst->metrics[jsReadString(ctx, argv[0])] = v;
    return JS_UNDEFINED;
}

}  // namespace

static JSValue contextMethods(JSContext* ctx, Instance& inst) {
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "query", JS_NewCFunction(ctx, jsQuery, "query", 2));
    JS_SetPropertyStr(ctx, obj, "spawn", JS_NewCFunction(ctx, jsSpawn, "spawn", 1));
    JS_SetPropertyStr(ctx, obj, "destroy", JS_NewCFunction(ctx, jsDestroy, "destroy", 1));
    JS_SetPropertyStr(ctx, obj, "add", JS_NewCFunction(ctx, jsAdd, "add", 3));
    JS_SetPropertyStr(ctx, obj, "remove", JS_NewCFunction(ctx, jsRemove, "remove", 2));
    JS_SetPropertyStr(ctx, obj, "setTransform", JS_NewCFunction(ctx, jsSetTransform, "setTransform", 2));
    JS_SetPropertyStr(ctx, obj, "setParent", JS_NewCFunction(ctx, jsSetParent, "setParent", 2));
    JS_SetPropertyStr(ctx, obj, "parent", JS_NewCFunction(ctx, jsParent, "parent", 1));
    JS_SetPropertyStr(ctx, obj, "worldMatrix", JS_NewCFunction(ctx, jsWorldMatrix, "worldMatrix", 1));
    JS_SetPropertyStr(ctx, obj, "children", JS_NewCFunction(ctx, jsChildren, "children", 1));
    JS_SetPropertyStr(ctx, obj, "alive", JS_NewCFunction(ctx, jsAlive, "alive", 1));
    JS_SetPropertyStr(ctx, obj, "random", JS_NewCFunction(ctx, jsRandom, "random", 1));
    JS_SetPropertyStr(ctx, obj, "metric", JS_NewCFunction(ctx, jsMetric, "metric", 2));

    attachInput(ctx, obj);
    attachActions(ctx, obj);
    attachSound(ctx, obj);
    attachComponentAccess(ctx, obj);
    attachEvents(ctx, obj);
    attachHostCalls(ctx, obj);
    attachRays(ctx, obj);
    for (const auto& [name, method] : inst.libraryMethods) JS_SetProperty(ctx, obj, name, JS_DupValue(ctx, method));
    attachRenderSettings(ctx, obj);
    attachResourceMethods(ctx, obj, inst);
    attachDevelopment(ctx, obj, inst);
    return obj;
}

JSValue buildStepContext(JSContext* ctx, Instance& inst) {
    if (JS_IsUndefined(inst.contextMethods)) inst.contextMethods = contextMethods(ctx, inst);
    if (JS_IsUndefined(inst.inputObject)) inst.inputObject = makeInput(ctx, inst.host->input);
    JSValue obj = JS_NewObjectProto(ctx, inst.contextMethods);
    JS_SetPropertyStr(ctx, obj, "tick", JS_NewBigUint64(ctx, inst.stepCtx->tick().value));
    JS_SetPropertyStr(ctx, obj, "dt", JS_NewFloat64(ctx, inst.stepCtx->exactDt()));
    JS_SetPropertyStr(ctx, obj, "input", JS_DupValue(ctx, inst.inputObject));
    return obj;
}

}  // namespace haniya::script
