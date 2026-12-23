#pragma once
// Reads the fields of a described object: names of enum values, handles and objects within it.
#include "Internal.hpp"
#include <haniya/render/Names.hpp>

namespace haniya::script {
// One of the names in Names.cpp. Leaves the target as it is when the field is absent.
template<class E, class To>
Status jsOptName(JSContext* ctx, JSValueConst obj, JsName key, To& to, const std::string& path) {
    std::string text;
    bool given = false;
    if (auto e = jsOptString(ctx, obj, key, text, path, &given)) return e;
    if (!given) return {};
    const auto value = render::named<E>(text);
    if (!value) return Error{ErrorCode::InvalidValue, path, "unknown '" + text + "', " + render::expected<E>()};
    to = *value;
    return {};
}
template<class E>
Status jsOptName(JSContext* ctx, JSValueConst obj, JsName key, E& to, const std::string& path) { return jsOptName<E, E>(ctx, obj, key, to, path); }
template<class E>
Status jsOptName(JSContext* ctx, JSValueConst obj, JsName key, std::optional<E>& to, const std::string& path) { return jsOptName<E, std::optional<E>>(ctx, obj, key, to, path); }

// A list of names that are bits of one value.
template<class E>
Status jsOptFlags(JSContext* ctx, JSValueConst obj, JsName key, E& to, const std::string& path) {
    JSValue v = jsGetProp(ctx, obj, key);
    const bool given = !JS_IsUndefined(v);
    JS_FreeValue(ctx, v);
    if (!given) return {};
    std::vector<std::string> list;
    if (auto e = parseStringArray(ctx, obj, key.text, list, path)) return e;
    to = E{};
    for (const auto& text : list) {
        const auto value = render::named<E>(text);
        if (!value) return Error{ErrorCode::InvalidValue, path, "unknown '" + text + "', " + render::expected<E>()};
        to = to | *value;
    }
    return {};
}

template<class Tag>
Status jsOptHandle(JSContext* ctx, JSValueConst obj, JsName key, render::Handle<Tag>& dst, std::string_view path) {
    JSValue v = jsGetProp(ctx, obj, key);
    if (JS_IsUndefined(v) || JS_IsNull(v)) { JS_FreeValue(ctx, v); return {}; }
    auto h = unpackHandle<Tag>(ctx, v, path);
    JS_FreeValue(ctx, v);
    if (auto* err = std::get_if<Error>(&h)) return *err;
    dst = std::get<render::Handle<Tag>>(h);
    return {};
}

inline Status parseSubObj(JSContext* ctx, JSValueConst obj, JsName key, std::string_view path,
                          const std::function<Status(JSValueConst)>& fn) {
    JSValue v = jsGetProp(ctx, obj, key);
    if (JS_IsUndefined(v)) { JS_FreeValue(ctx, v); return {}; }
    if (!JS_IsObject(v) || JS_IsNull(v) || JS_IsArray(v)) {
        JS_FreeValue(ctx, v);
        return Error{ErrorCode::InvalidValue, std::string(path), "expected object"};
    }
    auto err = fn(v);
    JS_FreeValue(ctx, v);
    return err;
}
}
