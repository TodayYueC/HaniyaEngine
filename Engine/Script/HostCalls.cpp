#include "Internal.hpp"
#include <cmath>

namespace haniya::script {
namespace {

Status parseTextStyle(JSContext* ctx, JSValueConst obj, float& size, std::uint8_t& align,
                      float& lineHeight, float& maxWidth, std::string_view prefix) {
    if (auto e = jsOptFloat(ctx, obj, "size", size, std::string(prefix) + ".size")) return e;
    if (auto e = jsOptFloat(ctx, obj, "lineHeight", lineHeight, std::string(prefix) + ".lineHeight")) return e;
    if (auto e = jsOptFloat(ctx, obj, "maxWidth", maxWidth, std::string(prefix) + ".maxWidth")) return e;
    JSValue a = JS_GetPropertyStr(ctx, obj, "align");
    if (!JS_IsUndefined(a)) {
        if (!JS_IsString(a)) {
            JS_FreeValue(ctx, a);
            return Error{ErrorCode::InvalidValue, std::string(prefix) + ".align", "expected 'left', 'center', or 'right'"};
        }
        const std::string as = jsReadString(ctx, a);
        JS_FreeValue(ctx, a);
        if (as == "left") align = 0;
        else if (as == "center") align = 1;
        else if (as == "right") align = 2;
        else return Error{ErrorCode::InvalidValue, std::string(prefix) + ".align", "unknown text align: " + as};
    } else JS_FreeValue(ctx, a);
    return {};
}

JSValue jsMeasureText(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->host->services.measureText)
        return throwError(ctx, Error{ErrorCode::Unsupported, "measureText", "text service is not enabled"});
    if (argc < 1 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "measureText", "expected text string"});
    TextStyle style{};
    if (argc > 1 && !JS_IsUndefined(argv[1])) {
        if (!JS_IsObject(argv[1]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, "measureText.style", "expected style object"});
        if (auto e = parseTextStyle(ctx, argv[1], style.size, style.align, style.lineHeight, style.maxWidth, "measureText"))
            return throwError(ctx, *e);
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
    if (!inst || !inst->stepCtx)
        return throwError(ctx, Error{ErrorCode::Locked, "setLabel", "outside step"});
    if (!inst->host->services.setLabel)
        return throwError(ctx, Error{ErrorCode::Unsupported, "setLabel", "text label service is not enabled"});
    if (argc < 2 || !JS_IsObject(argv[1]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "setLabel", "expected (entity, labelDesc)"});
    auto target = unpackTarget(ctx, argv[0], *inst, "setLabel.entity");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    LabelDesc desc{};
    JSValue t = JS_GetPropertyStr(ctx, argv[1], "text");
    if (!JS_IsString(t)) {
        JS_FreeValue(ctx, t);
        return throwError(ctx, Error{ErrorCode::InvalidValue, "setLabel.text", "expected text string"});
    }
    desc.text = jsReadString(ctx, t);
    JS_FreeValue(ctx, t);
    if (auto e = parseTextStyle(ctx, argv[1], desc.size, desc.align, desc.lineHeight, desc.maxWidth, "setLabel"))
        return throwError(ctx, *e);
    float rgba[4]{desc.color.r, desc.color.g, desc.color.b, desc.color.a};
    if (auto e = jsOptFloatArray(ctx, argv[1], "color", rgba, 4, "setLabel.color"))
        return throwError(ctx, *e);
    desc.color = {rgba[0], rgba[1], rgba[2], rgba[3]};
    if (auto e = jsOptUint32(ctx, argv[1], "layers", desc.layers, "setLabel.layers"))
        return throwError(ctx, *e);
    if (auto e = jsOptBool(ctx, argv[1], "pickable", desc.pickable, "setLabel.pickable"))
        return throwError(ctx, *e);
    if (auto err = inst->host->services.setLabel(*inst->stepCtx, std::get<world::Target>(target), desc))
        return throwError(ctx, *err);
    return JS_UNDEFINED;
}

JSValue jsPlaySound(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx)
        return throwError(ctx, Error{ErrorCode::Locked, "playSound", "outside step"});
    if (!inst->host->services.playSound)
        return throwError(ctx, Error{ErrorCode::Unsupported, "playSound", "audio service is not enabled"});
    if (argc < 1 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "playSound", "expected sound cue string"});
    SoundPlay play{};
    play.cue = jsReadString(ctx, argv[0]);
    if (argc > 1 && !JS_IsUndefined(argv[1])) {
        if (!JS_IsObject(argv[1]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, "playSound.opts", "expected options object"});
        if (auto e = jsOptFloat(ctx, argv[1], "gain", play.gain, "playSound.gain"))
            return throwError(ctx, *e);
        if (auto e = jsOptFloat(ctx, argv[1], "pan", play.pan, "playSound.pan"))
            return throwError(ctx, *e);
    }
    if (!std::isfinite(play.gain) || play.gain < 0.0f || play.gain > 1.0f ||
        !std::isfinite(play.pan) || play.pan < -1.0f || play.pan > 1.0f)
        return throwError(ctx, Error{ErrorCode::OutOfRange, "playSound", "gain must be in [0,1] and pan in [-1,1]"});
    if (auto err = inst->host->services.playSound(play)) return throwError(ctx, *err);
    return JS_UNDEFINED;
}

}  // namespace

void attachHostCalls(JSContext* ctx, JSValue obj) {
    JS_SetPropertyStr(ctx, obj, "measureText", JS_NewCFunction(ctx, jsMeasureText, "measureText", 2));
    JS_SetPropertyStr(ctx, obj, "setLabel", JS_NewCFunction(ctx, jsSetLabel, "setLabel", 2));
    JS_SetPropertyStr(ctx, obj, "playSound", JS_NewCFunction(ctx, jsPlaySound, "playSound", 2));
}

}  // namespace haniya::script
