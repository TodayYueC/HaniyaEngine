#include "Internal.hpp"
#include <cmath>
#include <cstring>

namespace haniya::script {

bool parsePixelFormat(std::string_view s, render::PixelFormat& out) noexcept {
    using F = render::PixelFormat;
    if (s == "rgba8") { out = F::RGBA8; return true; }
    if (s == "r8") { out = F::R8; return true; }
    if (s == "rg8") { out = F::RG8; return true; }
    if (s == "rgba16f") { out = F::RGBA16F; return true; }
    if (s == "rgba32f") { out = F::RGBA32F; return true; }
    if (s == "r16f") { out = F::R16F; return true; }
    if (s == "r32f") { out = F::R32F; return true; }
    if (s == "d32f") { out = F::D32F; return true; }
    return false;
}

bool parseTextureUsageFlag(std::string_view s, render::TextureUsage& flag) noexcept {
    using U = render::TextureUsage;
    if (s == "sampled") { flag = U::Sampled; return true; }
    if (s == "renderTarget") { flag = U::RenderTarget; return true; }
    if (s == "storage") { flag = U::Storage; return true; }
    if (s == "transferSrc") { flag = U::TransferSrc; return true; }
    if (s == "transferDst") { flag = U::TransferDst; return true; }
    return false;
}

bool parseFilter(std::string_view s, render::Filter& out) noexcept {
    if (s == "linear") { out = render::Filter::Linear; return true; }
    if (s == "nearest") { out = render::Filter::Nearest; return true; }
    return false;
}

namespace {
bool parseWrap(JSContext* ctx, JSValueConst v, std::optional<render::Wrap>& out) {
    if (!JS_IsString(v)) return false;
    const auto s = jsReadString(ctx, v);
    if (s == "repeat") out = render::Wrap::Repeat;
    else if (s == "clamp") out = render::Wrap::Clamp;
    else if (s == "mirror") out = render::Wrap::Mirror;
    else return false;
    return true;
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

namespace {

bool parseBufferUsageFlag(std::string_view s, render::BufferUsage& flag) noexcept {
    using U = render::BufferUsage;
    if (s == "uniform") { flag = U::Uniform; return true; }
    if (s == "storage") { flag = U::Storage; return true; }
    if (s == "indirect") { flag = U::Indirect; return true; }
    if (s == "vertex") { flag = U::Vertex; return true; }
    if (s == "index") { flag = U::Index; return true; }
    if (s == "transferSrc") { flag = U::TransferSrc; return true; }
    if (s == "transferDst") { flag = U::TransferDst; return true; }
    return false;
}

}  // namespace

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

    std::string fmt;
    bool hasFmt = false;
    if (auto e = jsOptString(ctx, obj, "format", fmt, "texture.format", &hasFmt)) return e;
    if (hasFmt && !parsePixelFormat(fmt, tex.format))
        return Error{ErrorCode::InvalidValue, "texture.format",
                     "expected rgba8, r8, rg8, rgba16f, rgba32f, r16f, r32f, or d32f"};

    std::string dim;
    bool hasDimStr = false;
    if (auto e = jsOptString(ctx, obj, "dimension", dim, "texture.dimension", &hasDimStr)) return e;
    if (hasDimStr) {
        if (dim == "2d") tex.dimension = render::TextureDimension::Tex2D;
        else if (dim == "cube") { tex.dimension = render::TextureDimension::Cube; tex.layers = 6; }
        else if (dim == "2dArray") tex.dimension = render::TextureDimension::Tex2DArray;
        else return Error{ErrorCode::InvalidValue, "texture.dimension", "expected '2d', 'cube', or '2dArray'"};
    }
    if (auto e = jsOptUint32(ctx, obj, "layers", tex.layers, "texture.layers")) return e;

    std::string filter;
    bool hasFilter = false;
    if (auto e = jsOptString(ctx, obj, "filter", filter, "texture.filter", &hasFilter)) return e;
    if (hasFilter && !parseFilter(filter, tex.filter))
        return Error{ErrorCode::InvalidValue, "texture.filter", "expected 'linear' or 'nearest'"};

    std::optional<render::Wrap> wrap;
    if (auto e = jsOptWrap(ctx, obj, wrap, tex.wrapV, "texture.wrap")) return e;
    if (wrap) tex.wrap = *wrap;
    if (auto e = jsOptional<bool>(ctx, obj, "mipmaps", tex.mipmaps, "texture.mipmaps", jsOptBool)) return e;

    JSValue usageVal = JS_GetPropertyStr(ctx, obj, "usage");
    if (!JS_IsUndefined(usageVal)) {
        if (!JS_IsArray(usageVal)) {
            JS_FreeValue(ctx, usageVal);
            return Error{ErrorCode::InvalidValue, "texture.usage", "expected array of usage flags"};
        }
        std::int64_t len = 0;
        JS_GetLength(ctx, usageVal, &len);
        tex.usage = render::TextureUsage::None;
        for (std::int64_t i = 0; i < len; ++i) {
            JSValue item = JS_GetPropertyUint32(ctx, usageVal, static_cast<std::uint32_t>(i));
            const std::string s = jsReadString(ctx, item);
            const bool isStr = JS_IsString(item);
            JS_FreeValue(ctx, item);
            render::TextureUsage flag = render::TextureUsage::None;
            if (!isStr || !parseTextureUsageFlag(s, flag)) {
                JS_FreeValue(ctx, usageVal);
                return Error{ErrorCode::InvalidValue, "texture.usage", "unknown texture usage flag"};
            }
            tex.usage = tex.usage | flag;
        }
    }
    JS_FreeValue(ctx, usageVal);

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

JSValue jsCreateBuffer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "createBuffer");
    if (!tx) return JS_EXCEPTION;
    if (argc < 1 || !JS_IsObject(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "createBuffer", "expected buffer descriptor"});
    render::BufferData buf;
    JSValue uProp = JS_GetPropertyStr(ctx, argv[0], "usage");
    if (!JS_IsArray(uProp)) {
        JS_FreeValue(ctx, uProp);
        return throwError(ctx, Error{ErrorCode::InvalidValue, "buffer.usage", "expected array of buffer usage flags"});
    }
    std::int64_t len = 0;
    JS_GetLength(ctx, uProp, &len);
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue item = JS_GetPropertyUint32(ctx, uProp, static_cast<std::uint32_t>(i));
        const std::string s = jsReadString(ctx, item);
        const bool isStr = JS_IsString(item);
        JS_FreeValue(ctx, item);
        render::BufferUsage flag = render::BufferUsage::None;
        if (!isStr || !parseBufferUsageFlag(s, flag)) {
            JS_FreeValue(ctx, uProp);
            return throwError(ctx, Error{ErrorCode::InvalidValue, "buffer.usage", "unknown buffer usage flag"});
        }
        buf.usage = buf.usage | flag;
    }
    JS_FreeValue(ctx, uProp);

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
