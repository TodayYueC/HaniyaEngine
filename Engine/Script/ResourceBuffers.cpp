#include "Fields.hpp"
#include <cmath>
#include <cstring>

namespace haniya::script {

namespace {
bool parseWrap(JSContext* ctx, JSValueConst v, std::optional<render::Wrap>& out) {
    if (!JS_IsString(v)) return false;
    out = render::named<render::Wrap>(jsReadString(ctx, v));
    return out.has_value();
}
}  // namespace

Status jsOptWrap(JSContext* ctx, JSValueConst obj, std::optional<render::Wrap>& wrap, std::optional<render::Wrap>& wrapV,
                 const std::string& path) {
    JSValue v = JS_GetPropertyStr(ctx, obj, "wrap");
    bool ok = JS_IsUndefined(v);
    if (JS_IsArray(v)) {
        std::int64_t len = 0;
        JS_GetLength(ctx, v, &len);
        JSValue x = JS_GetPropertyUint32(ctx, v, 0), y = JS_GetPropertyUint32(ctx, v, 1);
        ok = len == 2 && parseWrap(ctx, x, wrap) && parseWrap(ctx, y, wrapV);
        JS_FreeValue(ctx, x);
        JS_FreeValue(ctx, y);
    } else if (!ok) {
        ok = parseWrap(ctx, v, wrap);
    }
    JS_FreeValue(ctx, v);
    if (ok) return {};
    return Error{ErrorCode::InvalidValue, path, "expected 'repeat', 'clamp', 'mirror' or a pair of them for [u, v]"};
}

Status parseTextureDesc(JSContext* ctx, JSValueConst obj, render::TextureData& tex, std::string& name) {
    if (!JS_IsObject(obj))
        return Error{ErrorCode::InvalidValue, "texture", "expected texture descriptor"};
    JSValue wProp = JS_GetPropertyStr(ctx, obj, "width");
    JSValue hProp = JS_GetPropertyStr(ctx, obj, "height");
    const bool hasDim = !JS_IsUndefined(wProp) && !JS_IsUndefined(hProp);
    JS_FreeValue(ctx, wProp);
    JS_FreeValue(ctx, hProp);
    if (!hasDim)
        return Error{ErrorCode::InvalidValue, "texture", "width and height required"};
    if (auto e = jsOptUint32(ctx, obj, "width", tex.width, "texture.width")) return e;
    if (auto e = jsOptUint32(ctx, obj, "height", tex.height, "texture.height")) return e;

    if (auto e = jsOptName(ctx, obj, "format", tex.format, "texture.format")) return e;
    if (auto e = jsOptName(ctx, obj, "dimension", tex.dimension, "texture.dimension")) return e;
    if (tex.dimension == render::TextureDimension::Cube) tex.layers = 6;
    if (auto e = jsOptUint32(ctx, obj, "layers", tex.layers, "texture.layers")) return e;
    if (tex.dimension == render::TextureDimension::Tex3D)
        if (auto e = jsOptUint32(ctx, obj, "depth", tex.layers, "texture.depth")) return e;
    if (auto e = jsOptName(ctx, obj, "filter", tex.filter, "texture.filter")) return e;

    std::optional<render::Wrap> wrap;
    if (auto e = jsOptWrap(ctx, obj, wrap, tex.wrapV, "texture.wrap")) return e;
    if (wrap) tex.wrap = *wrap;
    if (auto e = jsOptional<bool>(ctx, obj, "mipmaps", tex.mipmaps, "texture.mipmaps", jsOptBool)) return e;

    if (auto e = jsOptFlags(ctx, obj, "usage", tex.usage, "texture.usage")) return e;

    JSValue pix = JS_GetPropertyStr(ctx, obj, "pixels");
    if (!JS_IsUndefined(pix) && !JS_IsNull(pix)) {
        if (!jsReadByteView(ctx, pix, tex.pixels)) {
            JS_FreeValue(ctx, pix);
            return Error{ErrorCode::InvalidValue, "texture.pixels", "expected TypedArray/ArrayBufferView"};
        }
    }
    JS_FreeValue(ctx, pix);

    if (!render::supportsSrgb(tex))
        tex.srgb = false;
    if (auto e = jsOptBool(ctx, obj, "srgb", tex.srgb, "texture.srgb")) return e;

    if (auto e = jsOptString(ctx, obj, "name", name, "texture.name")) return e;
    return {};
}

JSValue jsReplaceTexture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "replaceTexture");
    if (!tx) return JS_EXCEPTION;
    if (argc < 2)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "replaceTexture", "expected (handle, desc)"});
    auto th = unpackHandle<render::TextureTag>(ctx, argv[0], "replaceTexture.handle");
    if (auto* err = std::get_if<Error>(&th)) return throwError(ctx, *err);
    render::TextureData tex;
    std::string name;
    if (auto err = parseTextureDesc(ctx, argv[1], tex, name)) return throwError(ctx, *err);
    if (auto err = tx->replace(std::get<render::TextureHandle>(th), std::move(tex)))
        return throwError(ctx, *err);
    return JS_UNDEFINED;
}

JSValue jsUpdateTexture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "updateTexture");
    if (!tx) return JS_EXCEPTION;
    if (argc < 2 || !JS_IsObject(argv[1])) return throwError(ctx, Error{ErrorCode::InvalidValue, "updateTexture", "expected (handle, { x, y, width, height, pixels })"});
    auto th = unpackHandle<render::TextureTag>(ctx, argv[0], "updateTexture.handle");
    if (auto* err = std::get_if<Error>(&th)) return throwError(ctx, *err);
    render::TextureRegion region;
    if (auto e = jsOptUint32(ctx, argv[1], "x", region.x, "updateTexture.x")) return throwError(ctx, *e);
    if (auto e = jsOptUint32(ctx, argv[1], "y", region.y, "updateTexture.y")) return throwError(ctx, *e);
    if (auto e = jsOptUint32(ctx, argv[1], "width", region.width, "updateTexture.width")) return throwError(ctx, *e);
    if (auto e = jsOptUint32(ctx, argv[1], "height", region.height, "updateTexture.height")) return throwError(ctx, *e);
    if (auto e = jsOptUint32(ctx, argv[1], "layer", region.layer, "updateTexture.layer")) return throwError(ctx, *e);
    std::vector<std::uint8_t> bytes;
    JSValue pixels = JS_GetPropertyStr(ctx, argv[1], "pixels");
    const bool read = jsReadByteView(ctx, pixels, bytes);
    JS_FreeValue(ctx, pixels);
    if (!read) return throwError(ctx, Error{ErrorCode::InvalidValue, "updateTexture.pixels", "expected TypedArray/ArrayBufferView"});
    if (auto err = tx->updateTexture(std::get<render::TextureHandle>(th), region, std::as_bytes(std::span(bytes)))) return throwError(ctx, *err);
    return JS_UNDEFINED;
}

JSValue jsCreateBuffer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "createBuffer");
    if (!tx) return JS_EXCEPTION;
    if (argc < 1 || !JS_IsObject(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "createBuffer", "expected buffer descriptor"});
    render::BufferData buf;
    if (auto e = jsOptFlags(ctx, argv[0], "usage", buf.usage, "buffer.usage")) return throwError(ctx, *e);

    if (auto e = jsOptSize(ctx, argv[0], "size", buf.size, "buffer.size")) return throwError(ctx, *e);

    JSValue dataProp = JS_GetPropertyStr(ctx, argv[0], "data");
    if (!JS_IsUndefined(dataProp) && !JS_IsNull(dataProp)) {
        if (!jsReadByteView(ctx, dataProp, buf.data)) {
            JS_FreeValue(ctx, dataProp);
            return throwError(ctx, Error{ErrorCode::InvalidValue, "buffer.data", "expected TypedArray/ArrayBufferView"});
        }
        if (buf.size == 0) buf.size = buf.data.size();
    }
    JS_FreeValue(ctx, dataProp);

    std::string name;
    if (auto e = jsOptString(ctx, argv[0], "name", name, "buffer.name")) return throwError(ctx, *e);
    auto res = tx->buffer(std::move(buf), std::move(name));
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::BufferHandle>(res));
}

JSValue jsUpdateBuffer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "updateBuffer");
    if (!tx) return JS_EXCEPTION;
    if (argc < 3)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "updateBuffer", "expected (handle, byteOffset, data)"});
    auto bh = unpackHandle<render::BufferTag>(ctx, argv[0], "updateBuffer.handle");
    if (auto* err = std::get_if<Error>(&bh)) return throwError(ctx, *err);
    double offD = 0;
    if (!jsReadNumber(ctx, argv[1], offD) || std::floor(offD) != offD || offD < 0.0 || offD > 4294967295.0)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "updateBuffer.offset", "expected non-negative byte offset"});
    std::vector<std::uint8_t> bytes;
    if (!jsReadByteView(ctx, argv[2], bytes))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "updateBuffer.data", "expected TypedArray/ArrayBufferView"});
    if (auto err = tx->updateBuffer(std::get<render::BufferHandle>(bh), static_cast<std::uint64_t>(offD),
                                    std::as_bytes(std::span(bytes))))
        return throwError(ctx, *err);
    return JS_UNDEFINED;
}

}  // namespace haniya::script
