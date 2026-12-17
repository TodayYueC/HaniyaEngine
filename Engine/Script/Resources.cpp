#include "Internal.hpp"
#include <cmath>
#include <cstring>

namespace haniya::script {
namespace {

bool readFloatBuf(JSContext* ctx, JSValueConst val, std::vector<float>& out) {
    const int taType = JS_GetTypedArrayType(val);
    if (taType == JS_TYPED_ARRAY_FLOAT32) {
        std::size_t off = 0, len = 0, bpe = 0;
        JSValue ab = JS_GetTypedArrayBuffer(ctx, val, &off, &len, &bpe);
        if (JS_IsException(ab)) return false;
        std::size_t total = 0;
        const auto* ptr = JS_GetArrayBuffer(ctx, &total, ab);
        if (!ptr) { JS_FreeValue(ctx, ab); return false; }
        out.resize(len / sizeof(float));
        if (len) std::memcpy(out.data(), ptr + off, len);
        JS_FreeValue(ctx, ab);
        return true;
    }
    if (!JS_IsArray(val)) return false;
    std::int64_t len = 0;
    JS_GetLength(ctx, val, &len);
    out.resize(static_cast<std::size_t>(len));
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue e = JS_GetPropertyUint32(ctx, val, static_cast<std::uint32_t>(i));
        double d = 0;
        const bool ok = jsReadNumber(ctx, e, d);
        JS_FreeValue(ctx, e);
        if (!ok) return false;
        out[static_cast<std::size_t>(i)] = static_cast<float>(d);
    }
    return true;
}

bool readIndexBuf(JSContext* ctx, JSValueConst val, std::vector<std::uint32_t>& out) {
    const int taType = JS_GetTypedArrayType(val);
    if (taType == JS_TYPED_ARRAY_UINT32 || taType == JS_TYPED_ARRAY_UINT16) {
        std::size_t off = 0, len = 0, bpe = 0;
        JSValue ab = JS_GetTypedArrayBuffer(ctx, val, &off, &len, &bpe);
        if (JS_IsException(ab)) return false;
        std::size_t total = 0;
        const auto* ptr = JS_GetArrayBuffer(ctx, &total, ab);
        if (!ptr) { JS_FreeValue(ctx, ab); return false; }
        if (taType == JS_TYPED_ARRAY_UINT32) {
            out.resize(len / 4);
            if (len) std::memcpy(out.data(), ptr + off, len);
        } else {
            out.resize(len / 2);
            const auto* src = reinterpret_cast<const std::uint16_t*>(ptr + off);
            for (std::size_t i = 0; i < out.size(); ++i) out[i] = src[i];
        }
        JS_FreeValue(ctx, ab);
        return true;
    }
    if (!JS_IsArray(val)) return false;
    std::int64_t len = 0;
    JS_GetLength(ctx, val, &len);
    out.resize(static_cast<std::size_t>(len));
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue e = JS_GetPropertyUint32(ctx, val, static_cast<std::uint32_t>(i));
        double d = 0;
        const bool ok = jsReadNumber(ctx, e, d) && std::floor(d) == d && d >= 0.0 && d <= 4294967295.0;
        JS_FreeValue(ctx, e);
        if (!ok) return false;
        out[static_cast<std::size_t>(i)] = static_cast<std::uint32_t>(d);
    }
    return true;
}

render::Resources::Transaction* requireResourceTx(JSContext* ctx, Instance* inst, std::string_view op) {
    if (!inst || !inst->stepCtx) {
        throwError(ctx, Error{ErrorCode::Locked, std::string(op), "outside step"});
        return nullptr;
    }
    if (inst->activePhase == world::Phase::Publish) {
        throwError(ctx, Error{ErrorCode::Locked, std::string(op), "cannot create render resources in Publish phase"});
        return nullptr;
    }
    auto* tx = inst->host ? inst->host->ensureStepTx() : nullptr;
    if (!tx) throwError(ctx, Error{ErrorCode::Unsupported, std::string(op), "render resources not enabled"});
    return tx;
}

JSValue jsCreateMesh(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "createMesh");
    if (!tx) return JS_EXCEPTION;
    if (argc < 1 || !JS_IsObject(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "createMesh", "expected mesh descriptor"});
    render::MeshData mesh;
    std::vector<float> pos, norm, uv, col;
    JSValue pProp = JS_GetPropertyStr(ctx, argv[0], "positions");
    const bool okPos = readFloatBuf(ctx, pProp, pos) && !pos.empty() && (pos.size() % 3 == 0);
    JS_FreeValue(ctx, pProp);
    if (!okPos) return throwError(ctx, Error{ErrorCode::InvalidValue, "mesh.positions", "expected Float32Array/array of length 3*N"});
    mesh.positions.resize(pos.size() / 3);
    for (std::size_t i = 0; i < mesh.positions.size(); ++i)
        mesh.positions[i] = {pos[i * 3], pos[i * 3 + 1], pos[i * 3 + 2]};

    JSValue iProp = JS_GetPropertyStr(ctx, argv[0], "indices");
    const bool okIdx = readIndexBuf(ctx, iProp, mesh.indices) && !mesh.indices.empty();
    JS_FreeValue(ctx, iProp);
    if (!okIdx) return throwError(ctx, Error{ErrorCode::InvalidValue, "mesh.indices", "expected Uint32Array/Uint16Array/array"});

    JSValue nProp = JS_GetPropertyStr(ctx, argv[0], "normals");
    if (!JS_IsUndefined(nProp)) {
        if (!readFloatBuf(ctx, nProp, norm) || norm.size() != pos.size()) {
            JS_FreeValue(ctx, nProp);
            return throwError(ctx, Error{ErrorCode::InvalidValue, "mesh.normals", "expected 3*N floats"});
        }
        mesh.normals.resize(norm.size() / 3);
        for (std::size_t i = 0; i < mesh.normals.size(); ++i)
            mesh.normals[i] = {norm[i * 3], norm[i * 3 + 1], norm[i * 3 + 2]};
    }
    JS_FreeValue(ctx, nProp);

    JSValue uProp = JS_GetPropertyStr(ctx, argv[0], "uvs");
    if (!JS_IsUndefined(uProp)) {
        if (!readFloatBuf(ctx, uProp, uv) || uv.size() != mesh.positions.size() * 2) {
            JS_FreeValue(ctx, uProp);
            return throwError(ctx, Error{ErrorCode::InvalidValue, "mesh.uvs", "expected 2*N floats"});
        }
        mesh.uvs.resize(uv.size() / 2);
        for (std::size_t i = 0; i < mesh.uvs.size(); ++i) mesh.uvs[i] = {uv[i * 2], uv[i * 2 + 1]};
    }
    JS_FreeValue(ctx, uProp);

    JSValue cProp = JS_GetPropertyStr(ctx, argv[0], "colors");
    if (!JS_IsUndefined(cProp)) {
        if (!readFloatBuf(ctx, cProp, col) || col.size() != mesh.positions.size() * 4) {
            JS_FreeValue(ctx, cProp);
            return throwError(ctx, Error{ErrorCode::InvalidValue, "mesh.colors", "expected 4*N floats"});
        }
        mesh.colors.resize(col.size() / 4);
        for (std::size_t i = 0; i < mesh.colors.size(); ++i)
            mesh.colors[i] = {col[i * 4], col[i * 4 + 1], col[i * 4 + 2], col[i * 4 + 3]};
    }
    JS_FreeValue(ctx, cProp);

    std::string name;
    if (auto e = jsOptString(ctx, argv[0], "name", name, "mesh.name")) return throwError(ctx, *e);
    auto res = tx->mesh(std::move(mesh), std::move(name));
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::MeshHandle>(res));
}

JSValue jsCreateTexture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "createTexture");
    if (!tx) return JS_EXCEPTION;
    if (argc < 1 || !JS_IsObject(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "createTexture", "expected texture descriptor"});
    render::TextureData tex;
    JSValue wProp = JS_GetPropertyStr(ctx, argv[0], "width");
    JSValue hProp = JS_GetPropertyStr(ctx, argv[0], "height");
    const bool hasDim = !JS_IsUndefined(wProp) && !JS_IsUndefined(hProp);
    JS_FreeValue(ctx, wProp); JS_FreeValue(ctx, hProp);
    if (!hasDim) return throwError(ctx, Error{ErrorCode::InvalidValue, "texture", "width and height required"});
    if (auto e = jsOptUint32(ctx, argv[0], "width", tex.width, "texture.width")) return throwError(ctx, *e);
    if (auto e = jsOptUint32(ctx, argv[0], "height", tex.height, "texture.height")) return throwError(ctx, *e);
    std::string fmt;
    bool hasFmt = false;
    if (auto e = jsOptString(ctx, argv[0], "format", fmt, "texture.format", &hasFmt)) return throwError(ctx, *e);
    if (hasFmt) {
        if (fmt == "r8") tex.format = render::PixelFormat::R8;
        else if (fmt != "rgba8")
            return throwError(ctx, Error{ErrorCode::InvalidValue, "texture.format", "expected 'rgba8' or 'r8'"});
    }
    if (auto e = jsOptBool(ctx, argv[0], "srgb", tex.srgb, "texture.srgb")) return throwError(ctx, *e);
    JSValue pix = JS_GetPropertyStr(ctx, argv[0], "pixels");
    std::size_t psize = 0;
    const auto* ptr = JS_GetUint8Array(ctx, &psize, pix);
    if (!ptr) {
        JS_FreeValue(ctx, pix);
        return throwError(ctx, Error{ErrorCode::InvalidValue, "texture.pixels", "expected Uint8Array"});
    }
    tex.pixels.assign(ptr, ptr + psize);
    JS_FreeValue(ctx, pix);
    std::string name;
    if (auto e = jsOptString(ctx, argv[0], "name", name, "texture.name")) return throwError(ctx, *e);
    auto res = tx->texture(std::move(tex), std::move(name));
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::TextureHandle>(res));
}

JSValue jsCreateMaterial(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "createMaterial");
    if (!tx) return JS_EXCEPTION;
    render::MaterialData mat;
    std::string name;
    if (argc > 0 && !JS_IsUndefined(argv[0])) {
        if (!JS_IsObject(argv[0]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, "createMaterial", "expected material descriptor"});
        float bc[4]{mat.baseColor.r, mat.baseColor.g, mat.baseColor.b, mat.baseColor.a};
        if (auto e = jsOptFloatArray(ctx, argv[0], "baseColor", bc, 4, "material.baseColor")) return throwError(ctx, *e);
        mat.baseColor = {bc[0], bc[1], bc[2], bc[3]};
        JSValue bt = JS_GetPropertyStr(ctx, argv[0], "baseTexture");
        if (!JS_IsUndefined(bt) && !JS_IsNull(bt)) {
            auto th = unpackHandle<render::TextureTag>(ctx, bt, "material.baseTexture");
            JS_FreeValue(ctx, bt);
            if (auto* err = std::get_if<Error>(&th)) return throwError(ctx, *err);
            mat.baseTexture = std::get<render::TextureHandle>(th);
        } else JS_FreeValue(ctx, bt);
        if (auto e = jsOptFloat(ctx, argv[0], "metallic", mat.metallic, "material.metallic")) return throwError(ctx, *e);
        if (auto e = jsOptFloat(ctx, argv[0], "roughness", mat.roughness, "material.roughness")) return throwError(ctx, *e);
        if (auto e = jsOptFloat(ctx, argv[0], "cutoff", mat.cutoff, "material.cutoff")) return throwError(ctx, *e);
        if (auto e = jsOptBool(ctx, argv[0], "unlit", mat.unlit, "material.unlit")) return throwError(ctx, *e);
        if (auto e = jsOptBool(ctx, argv[0], "doubleSided", mat.doubleSided, "material.doubleSided")) return throwError(ctx, *e);
        std::string alpha;
        bool hasAlpha = false;
        if (auto e = jsOptString(ctx, argv[0], "alpha", alpha, "material.alpha", &hasAlpha)) return throwError(ctx, *e);
        if (hasAlpha) {
            if (alpha == "mask") mat.alpha = render::AlphaMode::Mask;
            else if (alpha == "blend") mat.alpha = render::AlphaMode::Blend;
            else if (alpha != "opaque")
                return throwError(ctx, Error{ErrorCode::InvalidValue, "material.alpha", "expected 'opaque', 'mask', or 'blend'"});
        }
        if (auto e = jsOptString(ctx, argv[0], "shader", mat.shader, "material.shader")) return throwError(ctx, *e);
        if (auto e = jsOptString(ctx, argv[0], "name", name, "material.name")) return throwError(ctx, *e);
    }
    auto res = tx->material(std::move(mat), std::move(name));
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::MaterialHandle>(res));
}

JSValue jsAssetHandle(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || argc < 1 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "asset", "expected asset key string"});
    const std::string key = jsReadString(ctx, argv[0]);
    auto it = inst->uploadedAssets.find(key);
    if (it == inst->uploadedAssets.end())
        return throwError(ctx, Error{ErrorCode::MissingInput, key, "content asset not found"});
    const auto& a = it->second;
    if (magic == 0) return a.meshes.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.meshes.front());
    if (magic == 1) return a.materials.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.materials.front());
    return a.textures.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.textures.front());
}

}  // namespace

void attachResourceMethods(JSContext* ctx, JSValue obj, Instance&) {
    JS_SetPropertyStr(ctx, obj, "createMesh", JS_NewCFunction(ctx, jsCreateMesh, "createMesh", 1));
    JS_SetPropertyStr(ctx, obj, "createTexture", JS_NewCFunction(ctx, jsCreateTexture, "createTexture", 1));
    JS_SetPropertyStr(ctx, obj, "createMaterial", JS_NewCFunction(ctx, jsCreateMaterial, "createMaterial", 1));
    JS_SetPropertyStr(ctx, obj, "mesh", JS_NewCFunctionMagic(ctx, jsAssetHandle, "mesh", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, obj, "material", JS_NewCFunctionMagic(ctx, jsAssetHandle, "material", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, obj, "texture", JS_NewCFunctionMagic(ctx, jsAssetHandle, "texture", 1, JS_CFUNC_generic_magic, 2));
}

}  // namespace haniya::script
