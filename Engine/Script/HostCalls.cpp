#include "Internal.hpp"
#include <algorithm>
#include <span>

namespace haniya::script {

namespace {
Status parseStyle(JSContext* ctx, JSValueConst obj, TextContent& out, const std::string& at) {
    auto& style = out.style;
    if (auto e = jsOptFloat(ctx, obj, "size", style.size, at + ".size")) return e;
    if (auto e = jsOptFloat(ctx, obj, "lineHeight", style.lineHeight, at + ".lineHeight")) return e;
    if (auto e = jsOptFloat(ctx, obj, "maxWidth", style.maxWidth, at + ".maxWidth")) return e;
    if (auto e = jsOptFloat(ctx, obj, "pixels", out.pixels, at + ".pixels")) return e;
    if (auto e = jsOptString(ctx, obj, "font", style.font, at + ".font")) return e;
    if (auto e = jsOptBool(ctx, obj, "breakWords", style.breakWords, at + ".breakWords")) return e;
    if (auto e = jsOptString(ctx, obj, "language", style.language, at + ".language")) return e;
    const auto choice = [&](JsName key, const std::string& field, std::span<const char* const> names, std::uint8_t& value) -> Status {
        std::string chosen = names[value];
        if (auto e = jsOptString(ctx, obj, key, chosen, at + "." + field)) return e;
        const auto found = std::ranges::find(names, chosen);
        std::string known;
        for (const char* name : names) known += (known.empty() ? "" : ", ") + std::string(name);
        if (found == names.end()) return Error{ErrorCode::InvalidValue, at + "." + field, "unknown '" + chosen + "'; use " + known};
        return value = std::uint8_t(found - names.begin()), Status{};
    };
    static constexpr const char* aligns[] = {"left", "center", "right", "start", "end"};
    static constexpr const char* baselines[] = {"alphabetic", "top", "middle", "bottom"};
    static constexpr const char* directions[] = {"auto", "ltr", "rtl"};
    if (auto e = choice("align", "align", aligns, style.align)) return e;
    if (auto e = choice("baseline", "baseline", baselines, style.baseline)) return e;
    return choice("direction", "direction", directions, style.direction);
}

Status checkColor(const std::array<float, 4>& c, const std::string& at) {
    if (std::ranges::all_of(c, [](float v) { return v >= 0; }) && c[3] <= 1) return {};
    return Error{ErrorCode::InvalidValue, at, "expected numbers from 0, and an alpha up to 1"};
}

// What a text and each of its parts can have: for a part it takes the place of what the text has.
Status parseLook(JSContext* ctx, JSValueConst obj, TextSpan& span, const std::string& at) {
    if (auto e = jsOptFloat(ctx, obj, "letterSpacing", span.spacing, at + ".letterSpacing")) return e;
    if (auto e = jsOptString(ctx, obj, "features", span.features, at + ".features")) return e;
    const auto inner = [&](const char* key, auto& out, auto&& read) -> Status {
        JSValue v = JS_GetPropertyStr(ctx, obj, key);
        Status e;
        if (JS_IsNull(v)) out.reset();
        else if (JS_IsObject(v)) e = read(v, out.emplace(), at + "." + key);
        else if (!JS_IsUndefined(v)) e = Error{ErrorCode::InvalidValue, at + "." + key, "expected an object, or null for none"};
        return JS_FreeValue(ctx, v), e;
    };
    if (auto e = inner("outline", span.outline, [&](JSValueConst v, TextSpan::Edge& edge, const std::string& where) -> Status {
            if (auto e = jsOptFloat(ctx, v, "width", edge.width, where + ".width")) return e;
            if (auto e = jsOptFloatArray(ctx, v, "color", edge.color.data(), 4, where + ".color")) return e;
            return checkColor(edge.color, where + ".color");
        })) return e;
    return inner("shadow", span.shadow, [&](JSValueConst v, TextSpan::Shadow& shadow, const std::string& where) -> Status {
        if (auto e = jsOptFloat(ctx, v, "x", shadow.x, where + ".x")) return e;
        if (auto e = jsOptFloat(ctx, v, "y", shadow.y, where + ".y")) return e;
        if (auto e = jsOptFloat(ctx, v, "blur", shadow.blur, where + ".blur")) return e;
        if (auto e = jsOptFloatArray(ctx, v, "color", shadow.color.data(), 4, where + ".color")) return e;
        return checkColor(shadow.color, where + ".color");
    });
}

Status parseSpan(JSContext* ctx, JSValueConst obj, TextSpan& span, const std::string& at) {
    if (auto e = parseLook(ctx, obj, span, at)) return e;
    if (auto e = jsOptString(ctx, obj, "text", span.text, at + ".text")) return e;
    if (auto e = jsOptString(ctx, obj, "font", span.font, at + ".font")) return e;
    if (auto e = jsOptFloat(ctx, obj, "rise", span.rise, at + ".rise")) return e;
    const auto has = [&](const char* key) {
        JSValue v = JS_GetPropertyStr(ctx, obj, key);
        const bool given = !JS_IsUndefined(v);
        return JS_FreeValue(ctx, v), given;
    };
    if (has("size")) {
        span.size = 0.f;
        if (auto e = jsOptFloat(ctx, obj, "size", *span.size, at + ".size")) return e;
    }
    if (has("color")) {
        std::array<float, 4> color{};
        if (auto e = jsOptFloatArray(ctx, obj, "color", color.data(), 4, at + ".color")) return e;
        if (auto e = checkColor(color, at + ".color")) return e;
        span.color = color;
    }
    if (has("width") || has("height") || has("depth")) {
        std::array<float, 3> size{};
        if (auto e = jsOptFloat(ctx, obj, "width", size[0], at + ".width")) return e;
        if (auto e = jsOptFloat(ctx, obj, "height", size[1], at + ".height")) return e;
        if (auto e = jsOptFloat(ctx, obj, "depth", size[2], at + ".depth")) return e;
        if (!span.text.empty()) return Error{ErrorCode::InvalidValue, at, "a span has either text or a width and height for something else"};
        span.object = size;
    }
    return {};
}
}

Status parseText(JSContext* ctx, JSValueConst text, JSValueConst style, TextContent& out, std::string_view prefix) {
    const std::string at(prefix);
    TextSpan look;
    if (!JS_IsUndefined(style)) {
        if (!JS_IsObject(style)) return Error{ErrorCode::InvalidValue, at + ".style", "expected style object"};
        if (auto e = parseStyle(ctx, style, out, at)) return e;
        if (auto e = parseLook(ctx, style, look, at)) return e;
    }
    const auto& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (inst.contentGraph)
        if (auto e = notWaiting(inst, out.style.font)) return e;
    const auto add = [&](JSValueConst value, const std::string& where) -> Status {
        TextSpan span = look;
        if (JS_IsString(value)) span.text = jsReadString(ctx, value);
        else if (!JS_IsObject(value)) return Error{ErrorCode::InvalidValue, where, "expected text string or a span such as { text, color }"};
        else {
            if (auto e = parseSpan(ctx, value, span, where)) return e;
            if (inst.contentGraph && !span.font.empty())
                if (auto e = notWaiting(inst, span.font)) return e;
        }
        out.spans.push_back(std::move(span));
        return {};
    };
    if (!JS_IsArray(text)) {
        if (!JS_IsString(text)) return Error{ErrorCode::InvalidValue, at + ".text", "expected text string, or an array of strings and spans"};
        return add(text, at + ".text");
    }
    std::int64_t count = 0;
    JS_GetLength(ctx, text, &count);
    out.spans.reserve(std::size_t(count));
    for (std::int64_t i = 0; i < count; ++i) {
        JSValue each = JS_GetPropertyInt64(ctx, text, i);
        auto e = add(each, at + ".text[" + std::to_string(i) + "]");
        JS_FreeValue(ctx, each);
        if (e) return e;
    }
    return {};
}

namespace {

JSValue jsMeasureText(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->host->services.measureText)
        return throwError(ctx, Error{ErrorCode::Unsupported, "measureText", "text service is not enabled"});
    TextContent text;
    if (auto e = parseText(ctx, argc > 0 ? argv[0] : JS_UNDEFINED, argc > 1 ? argv[1] : JS_UNDEFINED, text, "measureText")) return throwError(ctx, *e);
    auto res = inst->host->services.measureText(text);
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    const auto& m = std::get<TextMetrics>(res);
    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "width", JS_NewFloat64(ctx, m.width));
    JS_SetPropertyStr(ctx, out, "height", JS_NewFloat64(ctx, m.height));
    JS_SetPropertyStr(ctx, out, "lines", JS_NewUint32(ctx, m.lines));
    JS_SetPropertyStr(ctx, out, "missing", JS_NewUint32(ctx, static_cast<std::uint32_t>(m.missing)));
    return out;
}

JSValue jsLayoutText(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->host->services.layoutText) return throwError(ctx, Error{ErrorCode::Unsupported, "layoutText", "text service is not enabled"});
    TextContent text;
    if (auto e = parseText(ctx, argc > 0 ? argv[0] : JS_UNDEFINED, argc > 1 ? argv[1] : JS_UNDEFINED, text, "layoutText")) return throwError(ctx, *e);
    auto res = inst->host->services.layoutText(text);
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    const auto& l = std::get<TextLayout>(res);
    const auto object = [&](std::initializer_list<std::pair<const char*, double>> numbers) {
        JSValue out = JS_NewObject(ctx);
        for (const auto& [key, value] : numbers) JS_SetPropertyStr(ctx, out, key, JS_NewFloat64(ctx, value));
        return out;
    };
    const auto& m = l.metrics;
    JSValue out = object({{"width", m.width}, {"height", m.height}, {"left", m.left}, {"right", m.right}, {"top", m.top}, {"bottom", m.bottom}, {"missing", double(m.missing)}});
    JSValue lines = JS_NewArray(ctx), letters = JS_NewArray(ctx), objects = JS_NewArray(ctx);
    for (std::uint32_t i = 0; i < l.lines.size(); ++i) {
        const auto& x = l.lines[i];
        JSValue one = object({{"from", x.from}, {"to", x.to}, {"left", x.left}, {"right", x.right}, {"baseline", x.baseline}, {"top", x.top}, {"bottom", x.bottom}});
        JS_SetPropertyStr(ctx, one, "rtl", JS_NewBool(ctx, x.backwards));
        JS_SetPropertyUint32(ctx, lines, i, one);
    }
    for (std::uint32_t i = 0; i < l.letters.size(); ++i) {
        const auto& x = l.letters[i];
        JSValue one = object({{"at", x.at}, {"line", x.line}, {"left", x.left}, {"right", x.right}});
        JS_SetPropertyStr(ctx, one, "rtl", JS_NewBool(ctx, x.backwards));
        JS_SetPropertyUint32(ctx, letters, i, one);
    }
    for (std::uint32_t i = 0; i < l.objects.size(); ++i) {
        const auto& x = l.objects[i];
        JS_SetPropertyUint32(ctx, objects, i, object({{"span", x.span}, {"left", x.left}, {"right", x.right}, {"top", x.top}, {"bottom", x.bottom}}));
    }
    JS_SetPropertyStr(ctx, out, "lines", lines);
    JS_SetPropertyStr(ctx, out, "letters", letters);
    JS_SetPropertyStr(ctx, out, "objects", objects);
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
    JSValue text = JS_GetPropertyStr(ctx, argv[1], "text");
    auto failed = parseText(ctx, text, argv[1], desc.content, "setLabel");
    JS_FreeValue(ctx, text);
    if (failed) return throwError(ctx, *failed);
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
    JS_SetPropertyStr(ctx, obj, "layoutText", JS_NewCFunction(ctx, jsLayoutText, "layoutText", 2));
    JS_SetPropertyStr(ctx, obj, "setLabel", JS_NewCFunction(ctx, jsSetLabel, "setLabel", 2));
}

}  // namespace haniya::script
