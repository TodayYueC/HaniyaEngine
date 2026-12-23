// Blending, colour channels, depth comparison and stencil, as materials and passes give them.
#include "Fields.hpp"

namespace haniya::script {
namespace {
Status blendPart(JSContext* ctx, JSValueConst obj, const char* name, std::optional<render::BlendPart>& to, const std::string& path) {
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    const std::string at = path + "." + name;
    Status error;
    if (JS_IsObject(v)) {
        render::BlendPart part;
        error = jsOptName(ctx, v, "src", part.src, at + ".src");
        if (!error) error = jsOptName(ctx, v, "dst", part.dst, at + ".dst");
        if (!error) error = jsOptName(ctx, v, "op", part.op, at + ".op");
        to = part;
    } else if (!JS_IsUndefined(v)) {
        error = Error{ErrorCode::InvalidValue, at, "expected { src, dst, op? }"};
    }
    JS_FreeValue(ctx, v);
    return error;
}

Status byte(JSContext* ctx, JSValueConst obj, JsName key, std::uint8_t& to, const std::string& path) {
    std::uint32_t value = to;
    if (auto e = jsOptUint32(ctx, obj, key, value, path)) return e;
    if (value > 255) return Error{ErrorCode::OutOfRange, path, "a stencil value has 8 bits, 0 to 255"};
    to = std::uint8_t(value);
    return {};
}
}

Status parseBlend(JSContext* ctx, JSValueConst obj, std::optional<render::BlendMode>& mode, std::optional<render::BlendState>& state, const std::string& path) {
    JSValue v = JS_GetPropertyStr(ctx, obj, "blend");
    Status error;
    if (JS_IsObject(v)) {
        std::optional<render::BlendPart> color, alpha;
        error = blendPart(ctx, v, "color", color, path + ".blend");
        if (!error) error = blendPart(ctx, v, "alpha", alpha, path + ".blend");
        if (!error && !color) error = Error{ErrorCode::InvalidValue, path + ".blend.color", "expected { src, dst, op? }"};
        if (!error) state = render::BlendState{*color, alpha.value_or(*color)};
    } else {
        error = jsOptName(ctx, obj, "blend", mode, path + ".blend");
    }
    JS_FreeValue(ctx, v);
    return error;
}

Status parseChannels(JSContext* ctx, JSValueConst obj, std::uint8_t& to, const std::string& path) {
    std::string text;
    bool given = false;
    if (auto e = jsOptString(ctx, obj, "channels", text, path + ".channels", &given)) return e;
    if (!given) return {};
    to = 0;
    for (const char c : text) {
        const auto at = std::string_view("rgba").find(c);
        if (at == std::string_view::npos) return Error{ErrorCode::InvalidValue, path + ".channels", "expected letters of \"rgba\", or \"\" for none"};
        to |= std::uint8_t(1u << at);
    }
    return {};
}

Status parsePixelState(JSContext* ctx, JSValueConst obj, std::optional<render::BlendMode>& mode, render::PixelState& state, const std::string& path) {
    if (auto e = parseBlend(ctx, obj, mode, state.blend, path)) return e;
    if (auto e = parseChannels(ctx, obj, state.channels, path)) return e;
    if (auto e = jsOptName(ctx, obj, "depthCompare", state.depthCompare, path + ".depthCompare")) return e;
    return parseSubObj(ctx, obj, "stencil", path + ".stencil", [&](JSValueConst v) -> Status {
        render::StencilState s;
        const std::string at = path + ".stencil";
        if (auto e = jsOptName(ctx, v, "compare", s.compare, at + ".compare")) return e;
        if (auto e = byte(ctx, v, "reference", s.reference, at + ".reference")) return e;
        if (auto e = byte(ctx, v, "readMask", s.readMask, at + ".readMask")) return e;
        if (auto e = byte(ctx, v, "writeMask", s.writeMask, at + ".writeMask")) return e;
        if (auto e = jsOptName(ctx, v, "fail", s.fail, at + ".fail")) return e;
        if (auto e = jsOptName(ctx, v, "depthFail", s.depthFail, at + ".depthFail")) return e;
        if (auto e = jsOptName(ctx, v, "pass", s.pass, at + ".pass")) return e;
        state.stencil = s;
        return {};
    });
}
}
