#include "Internal.hpp"
#include <cmath>

namespace haniya::script {
namespace {

bool checkCmdBudget(JSContext* ctx, Instance& inst) {
    if (inst.stepCommands >= inst.host->budget.commands) {
        throwError(ctx, Error{ErrorCode::Exhausted, "commands", "command budget exceeded"});
        return false;
    }
    ++inst.stepCommands;
    return true;
}

JSValue jsSpawn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "spawn", "outside step"});
    if (!checkCmdBudget(ctx, *inst)) return JS_EXCEPTION;
    auto token = inst->stepCtx->commands().spawn();
    inst->pendingSpawns.push_back(token);
    const std::int64_t tokenId = inst->nextPendingToken++;
    if (inst->stepCtx->view().hasComponentName("core.Origin")) {
        world::Origin origin;
        origin.module = inst->activeModule;
        origin.system = inst->activeSystem;
        origin.location = callerLocation(ctx);
        origin.tick = inst->stepCtx->tick();
        if (argc > 0 && JS_IsObject(argv[0])) {
            JSValue m = JS_GetPropertyStr(ctx, argv[0], "member");
            if (JS_IsString(m)) {
                origin.member = jsReadString(ctx, m);
            } else if (JS_IsArray(m)) {
                std::int64_t len = 0;
                JS_GetLength(ctx, m, &len);
                for (std::int64_t i = 0; i < len; ++i) {
                    JSValue seg = JS_GetPropertyUint32(ctx, m, static_cast<std::uint32_t>(i));
                    if (i) origin.member += '/';
                    origin.member += jsReadString(ctx, seg);
                    JS_FreeValue(ctx, seg);
                }
            }
            JS_FreeValue(ctx, m);
        }
        inst->stepCtx->commands().add<world::Origin>(token, std::move(origin));
    }
    return packPending(ctx, tokenId);
}

JSValue jsDestroy(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx || argc < 1) return throwError(ctx, Error{ErrorCode::InvalidValue, "destroy", "expected EntityId"});
    if (!checkCmdBudget(ctx, *inst)) return JS_EXCEPTION;
    auto target = unpackTarget(ctx, argv[0], *inst, "destroy");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    inst->stepCtx->commands().destroy(std::get<world::Target>(target));
    return JS_UNDEFINED;
}

JSValue jsSetTransform(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx || argc < 2) return throwError(ctx, Error{ErrorCode::InvalidValue, "setTransform", "expected (entity, transform)"});
    if (!checkCmdBudget(ctx, *inst)) return JS_EXCEPTION;
    auto target = unpackTarget(ctx, argv[0], *inst, "setTransform");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    auto tr = parseTransformJs(ctx, argv[1]);
    if (auto* err = std::get_if<Error>(&tr)) return throwError(ctx, *err);
    inst->stepCtx->commands().setTransform(std::get<world::Target>(target), std::get<world::Transform>(tr));
    return JS_UNDEFINED;
}

JSValue jsSetParent(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx || argc < 2) return throwError(ctx, Error{ErrorCode::InvalidValue, "setParent", "expected (child, parent)"});
    if (!checkCmdBudget(ctx, *inst)) return JS_EXCEPTION;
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
    if (!inst || !inst->stepCtx || argc < 2) return throwError(ctx, Error{ErrorCode::InvalidValue, "add", "expected (entity, component, data?)"});
    if (!checkCmdBudget(ctx, *inst)) return JS_EXCEPTION;
    auto target = unpackTarget(ctx, argv[0], *inst, "add.entity");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    const std::string name = jsCompName(ctx, argv[1]);
    JSValue data = argc >= 3 ? argv[2] : JS_UNDEFINED;
    auto& cmds = inst->stepCtx->commands();
    const auto tgt = std::get<world::Target>(target);

    if (auto core = tryAddCoreComponent(ctx, cmds, tgt, name, data)) {
        if (*core) return throwError(ctx, **core);
        return JS_UNDEFINED;
    }

    auto cit = inst->componentByName.find(name);
    auto tit = inst->host->componentTypes.find(name);
    if (cit == inst->componentByName.end() || tit == inst->host->componentTypes.end())
        return throwError(ctx, Error{ErrorCode::MissingComponent, name, "unknown component"});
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
    if (!inst || !inst->stepCtx || argc < 2) return throwError(ctx, Error{ErrorCode::InvalidValue, "remove", "expected (entity, component)"});
    if (!checkCmdBudget(ctx, *inst)) return JS_EXCEPTION;
    auto target = unpackTarget(ctx, argv[0], *inst, "remove.entity");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    const std::string name = jsCompName(ctx, argv[1]);
    auto tit = inst->host->componentTypes.find(name);
    if (tit == inst->host->componentTypes.end())
        return throwError(ctx, Error{ErrorCode::MissingComponent, name, "unknown component"});
    inst->stepCtx->commands().removePayload(std::get<world::Target>(target), tit->second, makeRemoveTypedPayload(tit->second));
    return JS_UNDEFINED;
}

JSValue jsParent(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx || argc < 1) return JS_NULL;
    auto h = unpackEntity(ctx, argv[0], inst->host->simulation->world().id(), "parent");
    if (auto* err = std::get_if<Error>(&h)) return throwError(ctx, *err);
    auto p = inst->stepCtx->parent(std::get<EntityHandle>(h));
    if (inst->stepCtx->violation()) return throwError(ctx, *inst->stepCtx->violation());
    return p ? packEntity(ctx, *p) : JS_NULL;
}

JSValue jsChildren(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx || argc < 1) return JS_NewArray(ctx);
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
    if (!inst || !inst->stepCtx || argc < 1) return JS_FALSE;
    auto h = unpackEntity(ctx, argv[0], inst->host->simulation->world().id(), "alive");
    if (auto* err = std::get_if<Error>(&h)) return throwError(ctx, *err);
    return JS_NewBool(ctx, inst->stepCtx->alive(std::get<EntityHandle>(h)));
}

JSValue jsRandom(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "random", "outside step"});
    const std::string stream = argc > 0 && JS_IsString(argv[0]) ? jsReadString(ctx, argv[0]) : "";
    return JS_NewFloat64(ctx, inst->stepCtx->random(stream).uniform());
}

JSValue jsAction(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx || argc < 1) return JS_NewFloat64(ctx, 0.0);
    return JS_NewFloat64(ctx, inst->stepCtx->actions().value(jsReadString(ctx, argv[0])));
}

JSValue jsActionPressed(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx || argc < 1) return JS_FALSE;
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

JSValue jsMeasureText(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->host->services.measureText)
        return throwError(ctx, Error{ErrorCode::Unsupported, "measureText", "text service is not enabled"});
    if (argc < 1 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "measureText", "expected text string"});
    TextStyle style{};
    if (argc > 1 && JS_IsObject(argv[1])) {
        double d = 0;
        auto num = [&](const char* k, float& dst) {
            JSValue p = JS_GetPropertyStr(ctx, argv[1], k);
            if (jsReadNumber(ctx, p, d)) dst = static_cast<float>(d);
            JS_FreeValue(ctx, p);
        };
        num("size", style.size); num("lineHeight", style.lineHeight); num("maxWidth", style.maxWidth);
        JSValue a = JS_GetPropertyStr(ctx, argv[1], "align");
        if (JS_IsString(a)) {
            const std::string as = jsReadString(ctx, a);
            if (as == "center") style.align = 1; else if (as == "right") style.align = 2;
        }
        JS_FreeValue(ctx, a);
    }
    auto res = inst->host->services.measureText(jsReadString(ctx, argv[0]), style);
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    const auto& m = std::get<TextMetrics>(res);
    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "width", JS_NewFloat64(ctx, m.width));
    JS_SetPropertyStr(ctx, out, "height", JS_NewFloat64(ctx, m.height));
    JS_SetPropertyStr(ctx, out, "lines", JS_NewUint32(ctx, m.lines));
    JS_SetPropertyStr(ctx, out, "missing", JS_NewUint32(ctx, static_cast<std::uint32_t>(m.missing)));
    return out;
}

JSValue jsSetLabel(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx || !inst->host->services.setLabel)
        return throwError(ctx, Error{ErrorCode::Unsupported, "setLabel", "text label service is not enabled"});
    if (argc < 2 || !JS_IsObject(argv[1]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "setLabel", "expected (entity, labelDesc)"});
    auto target = unpackTarget(ctx, argv[0], *inst, "setLabel.entity");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    LabelDesc desc{};
    JSValue t = JS_GetPropertyStr(ctx, argv[1], "text");
    desc.text = jsReadString(ctx, t);
    JS_FreeValue(ctx, t);
    double d = 0;
    auto num = [&](const char* k, float& dst) {
        JSValue p = JS_GetPropertyStr(ctx, argv[1], k);
        if (jsReadNumber(ctx, p, d)) dst = static_cast<float>(d);
        JS_FreeValue(ctx, p);
    };
    num("size", desc.size); num("lineHeight", desc.lineHeight); num("maxWidth", desc.maxWidth);
    JSValue a = JS_GetPropertyStr(ctx, argv[1], "align");
    if (JS_IsString(a)) {
        const std::string as = jsReadString(ctx, a);
        if (as == "center") desc.align = 1; else if (as == "right") desc.align = 2;
    }
    JS_FreeValue(ctx, a);
    JSValue c = JS_GetPropertyStr(ctx, argv[1], "color");
    if (!JS_IsUndefined(c)) {
        float rgba[4];
        if (jsReadFloatArray(ctx, c, rgba, 4)) desc.color = {rgba[0], rgba[1], rgba[2], rgba[3]};
    }
    JS_FreeValue(ctx, c);
    JSValue pick = JS_GetPropertyStr(ctx, argv[1], "pickable");
    if (JS_IsBool(pick)) desc.pickable = JS_ToBool(ctx, pick) != 0;
    JS_FreeValue(ctx, pick);
    if (auto err = inst->host->services.setLabel(*inst->stepCtx, std::get<world::Target>(target), desc))
        return throwError(ctx, *err);
    return JS_UNDEFINED;
}

JSValue jsPlaySound(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->host->services.playSound)
        return throwError(ctx, Error{ErrorCode::Unsupported, "playSound", "audio service is not enabled"});
    if (argc < 1 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "playSound", "expected sound cue string"});
    SoundPlay play{};
    play.cue = jsReadString(ctx, argv[0]);
    if (argc > 1 && JS_IsObject(argv[1])) {
        double d = 0;
        JSValue g = JS_GetPropertyStr(ctx, argv[1], "gain");
        if (jsReadNumber(ctx, g, d)) play.gain = static_cast<float>(d);
        JS_FreeValue(ctx, g);
        JSValue p = JS_GetPropertyStr(ctx, argv[1], "pan");
        if (jsReadNumber(ctx, p, d)) play.pan = static_cast<float>(d);
        JS_FreeValue(ctx, p);
    }
    if (!std::isfinite(play.gain) || play.gain < 0.0f || play.gain > 1.0f || !std::isfinite(play.pan) || play.pan < -1.0f || play.pan > 1.0f)
        return throwError(ctx, Error{ErrorCode::OutOfRange, "playSound", "gain must be in [0,1] and pan in [-1,1]"});
    if (auto err = inst->host->services.playSound(play)) return throwError(ctx, *err);
    return JS_UNDEFINED;
}

JSValue jsInputKey(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    std::int32_t code = -1;
    if (!inst || argc < 1 || JS_ToInt32(ctx, &code, argv[0]) != 0 || code < 0 || code >= static_cast<int>(InputState::keyCount))
        return JS_FALSE;
    const auto& in = inst->host->input;
    const auto v = magic == 0 ? in.keysDown[code] : magic == 1 ? in.keysPressed[code] : in.keysReleased[code];
    return JS_NewBool(ctx, v != 0);
}

JSValue jsInputMouse(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    std::int32_t btn = -1;
    if (!inst || argc < 1 || JS_ToInt32(ctx, &btn, argv[0]) != 0 || btn < 0 || btn >= static_cast<int>(InputState::mouseButtonCount))
        return JS_FALSE;
    const auto& in = inst->host->input;
    const auto v = magic == 0 ? in.mouseDown[btn] : magic == 1 ? in.mousePressed[btn] : in.mouseReleased[btn];
    return JS_NewBool(ctx, v != 0);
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
    JS_SetPropertyStr(ctx, obj, "measureText", JS_NewCFunction(ctx, jsMeasureText, "measureText", 2));
    JS_SetPropertyStr(ctx, obj, "setLabel", JS_NewCFunction(ctx, jsSetLabel, "setLabel", 2));
    JS_SetPropertyStr(ctx, obj, "playSound", JS_NewCFunction(ctx, jsPlaySound, "playSound", 2));

    const auto& in = inst.host->input;
    JSValue inp = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, inp, "width", JS_NewUint32(ctx, in.width));
    JS_SetPropertyStr(ctx, inp, "height", JS_NewUint32(ctx, in.height));
    JS_SetPropertyStr(ctx, inp, "logicalWidth", JS_NewUint32(ctx, in.logicalWidth));
    JS_SetPropertyStr(ctx, inp, "logicalHeight", JS_NewUint32(ctx, in.logicalHeight));
    JS_SetPropertyStr(ctx, inp, "dpiScale", JS_NewFloat64(ctx, in.dpiScale));
    JS_SetPropertyStr(ctx, inp, "focused", JS_NewBool(ctx, in.focused));
    JS_SetPropertyStr(ctx, inp, "mouseX", JS_NewFloat64(ctx, in.mouseX));
    JS_SetPropertyStr(ctx, inp, "mouseY", JS_NewFloat64(ctx, in.mouseY));
    JS_SetPropertyStr(ctx, inp, "mouseDx", JS_NewFloat64(ctx, in.mouseDx));
    JS_SetPropertyStr(ctx, inp, "mouseDy", JS_NewFloat64(ctx, in.mouseDy));
    JS_SetPropertyStr(ctx, inp, "wheelX", JS_NewFloat64(ctx, in.wheelX));
    JS_SetPropertyStr(ctx, inp, "wheelY", JS_NewFloat64(ctx, in.wheelY));
    JS_SetPropertyStr(ctx, inp, "text", JS_NewStringLen(ctx, in.text.data(), in.text.size()));
    JS_SetPropertyStr(ctx, inp, "keyDown", JS_NewCFunctionMagic(ctx, jsInputKey, "keyDown", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, inp, "keyPressed", JS_NewCFunctionMagic(ctx, jsInputKey, "keyPressed", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, inp, "keyReleased", JS_NewCFunctionMagic(ctx, jsInputKey, "keyReleased", 1, JS_CFUNC_generic_magic, 2));
    JS_SetPropertyStr(ctx, inp, "mouseDown", JS_NewCFunctionMagic(ctx, jsInputMouse, "mouseDown", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, inp, "mousePressed", JS_NewCFunctionMagic(ctx, jsInputMouse, "mousePressed", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, inp, "mouseReleased", JS_NewCFunctionMagic(ctx, jsInputMouse, "mouseReleased", 1, JS_CFUNC_generic_magic, 2));
    JS_SetPropertyStr(ctx, obj, "input", inp);

    attachResourceMethods(ctx, obj, inst);
    return obj;
}

}  // namespace haniya::script
