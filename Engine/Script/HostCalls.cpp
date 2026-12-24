#include "Internal.hpp"
#include <algorithm>
#include <span>

namespace haniya::script {

Status parseTextStyle(JSContext* ctx, JSValueConst obj, TextStyle& style, std::string_view prefix) {
    const std::string at(prefix);
    if (auto e = jsOptFloat(ctx, obj, "size", style.size, at + ".size")) return e;
    if (auto e = jsOptFloat(ctx, obj, "lineHeight", style.lineHeight, at + ".lineHeight")) return e;
    if (auto e = jsOptFloat(ctx, obj, "maxWidth", style.maxWidth, at + ".maxWidth")) return e;
    if (auto e = jsOptString(ctx, obj, "font", style.font, at + ".font")) return e;
    if (const auto& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx)); inst.contentGraph)
        if (auto e = notWaiting(inst, style.font)) return e;
    const auto choice = [&](JsName key, const std::string& field, std::span<const char* const> names, std::uint8_t& out) -> Status {
        std::string chosen = names[out];
        if (auto e = jsOptString(ctx, obj, key, chosen, at + "." + field)) return e;
        const auto found = std::ranges::find(names, chosen);
        std::string known;
        for (const char* name : names) known += (known.empty() ? "" : ", ") + std::string(name);
        if (found == names.end()) return Error{ErrorCode::InvalidValue, at + "." + field, "unknown '" + chosen + "'; use " + known};
        return out = std::uint8_t(found - names.begin()), Status{};
    };
    static constexpr const char* aligns[] = {"left", "center", "right"};
    static constexpr const char* baselines[] = {"alphabetic", "top", "middle", "bottom"};
    if (auto e = choice("align", "align", aligns, style.align)) return e;
    if (auto e = choice("baseline", "baseline", baselines, style.baseline)) return e;
    return {};
}

namespace {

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
        if (auto e = parseTextStyle(ctx, argv[1], style, "measureText"))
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
    TextStyle style;
    if (auto e = parseTextStyle(ctx, argv[1], style, "setLabel")) return throwError(ctx, *e);
    desc.size = style.size;
    desc.align = style.align;
    desc.baseline = style.baseline;
    desc.lineHeight = style.lineHeight;
    desc.maxWidth = style.maxWidth;
    desc.font = style.font;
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

}  // namespace

void attachHostCalls(JSContext* ctx, JSValue obj) {
    JS_SetPropertyStr(ctx, obj, "measureText", JS_NewCFunction(ctx, jsMeasureText, "measureText", 2));
    JS_SetPropertyStr(ctx, obj, "setLabel", JS_NewCFunction(ctx, jsSetLabel, "setLabel", 2));
}

}  // namespace haniya::script
