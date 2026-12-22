#include "Internal.hpp"
#include <cmath>

namespace haniya::script {
world::Pending spawnEntity(Instance& inst, std::string member, std::string location) {
    auto& commands = inst.stepCtx->commands();
    const auto token = commands.spawn();
    inst.pendingSpawns.push_back(token);
    ++inst.nextPendingToken;
    if (inst.stepCtx->view().hasComponentName("core.Origin")) {
        world::Origin origin;
        origin.module = inst.activeModule;
        origin.system = inst.activeSystem;
        origin.location = std::move(location);
        origin.tick = inst.stepCtx->tick();
        origin.member = std::move(member);
        commands.add<world::Origin>(token, std::move(origin));
    }
    return token;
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
    (void)spawnEntity(*inst, std::move(member), callerLocation(ctx));
    return packPending(ctx, inst->nextPendingToken - 1);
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
    auto h = unpackEntity(ctx, argv[0], inst->host->simulation->world().id(), "parent");
    if (auto* err = std::get_if<Error>(&h)) return throwError(ctx, *err);
    auto p = inst->stepCtx->parent(std::get<EntityHandle>(h));
    if (inst->stepCtx->violation()) return throwError(ctx, *inst->stepCtx->violation());
    return p ? packEntity(ctx, *p) : JS_NULL;
}

JSValue jsChildren(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "children", "outside step"});
    if (argc < 1) return throwError(ctx, Error{ErrorCode::InvalidValue, "children", "expected EntityId"});
    auto h = unpackEntity(ctx, argv[0], inst->host->simulation->world().id(), "children");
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
    return JS_NewBool(ctx, inst->stepCtx->alive(std::get<EntityHandle>(h)));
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

JSValue jsAction(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "action", "outside step"});
    if (argc < 1 || !JS_IsString(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, "action", "expected action name string"});
    return JS_NewFloat64(ctx, inst->stepCtx->actions().value(jsReadString(ctx, argv[0])));
}

JSValue jsActionPressed(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "actionPressed", "outside step"});
    if (argc < 1 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "actionPressed", "expected action name string"});
    return JS_NewBool(ctx, inst->stepCtx->actions().pressed(jsReadString(ctx, argv[0])));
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

JSValue buildStepContext(JSContext* ctx, Instance& inst) {
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "tick", JS_NewBigUint64(ctx, inst.stepCtx->tick().value));
    JS_SetPropertyStr(ctx, obj, "dt", JS_NewFloat64(ctx, inst.stepCtx->dt()));
    JS_SetPropertyStr(ctx, obj, "query", JS_NewCFunction(ctx, jsQuery, "query", 2));
    JS_SetPropertyStr(ctx, obj, "spawn", JS_NewCFunction(ctx, jsSpawn, "spawn", 1));
    JS_SetPropertyStr(ctx, obj, "destroy", JS_NewCFunction(ctx, jsDestroy, "destroy", 1));
    JS_SetPropertyStr(ctx, obj, "add", JS_NewCFunction(ctx, jsAdd, "add", 3));
    JS_SetPropertyStr(ctx, obj, "remove", JS_NewCFunction(ctx, jsRemove, "remove", 2));
    JS_SetPropertyStr(ctx, obj, "setTransform", JS_NewCFunction(ctx, jsSetTransform, "setTransform", 2));
    JS_SetPropertyStr(ctx, obj, "setParent", JS_NewCFunction(ctx, jsSetParent, "setParent", 2));
    JS_SetPropertyStr(ctx, obj, "parent", JS_NewCFunction(ctx, jsParent, "parent", 1));
    JS_SetPropertyStr(ctx, obj, "children", JS_NewCFunction(ctx, jsChildren, "children", 1));
    JS_SetPropertyStr(ctx, obj, "alive", JS_NewCFunction(ctx, jsAlive, "alive", 1));
    JS_SetPropertyStr(ctx, obj, "random", JS_NewCFunction(ctx, jsRandom, "random", 1));
    JS_SetPropertyStr(ctx, obj, "action", JS_NewCFunction(ctx, jsAction, "action", 1));
    JS_SetPropertyStr(ctx, obj, "actionPressed", JS_NewCFunction(ctx, jsActionPressed, "actionPressed", 1));
    JS_SetPropertyStr(ctx, obj, "metric", JS_NewCFunction(ctx, jsMetric, "metric", 2));

    attachInput(ctx, obj, inst);
    attachSound(ctx, obj);
    attachComponentAccess(ctx, obj);
    attachHostCalls(ctx, obj);
    attachResourceMethods(ctx, obj, inst);
    return obj;
}

}  // namespace haniya::script
