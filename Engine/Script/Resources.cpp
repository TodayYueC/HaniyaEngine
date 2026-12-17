#include "Internal.hpp"
#include <cmath>
#include <cstring>

namespace haniya::script {
namespace {

bool readFloatBuf(JSContext* ctx, JSValueConst val, std::vector<float>& out) {
    if (JS_IsUndefined(val) || JS_IsNull(val)) return true;
    const int taType = JS_GetTypedArrayType(val);
    if (taType == JS_TYPED_ARRAY_FLOAT32) {
        std::size_t off = 0, len = 0, bpe = 0;
        JSValue ab = JS_GetTypedArrayBuffer(ctx, val, &off, &len, &bpe);
        if (JS_IsException(ab)) return false;
        std::size_t total = 0;
        const auto* ptr = JS_GetArrayBuffer(ctx, &total, ab);
        JS_FreeValue(ctx, ab);
        if (!ptr) return false;
        out.resize(len / sizeof(float));
        if (len) std::memcpy(out.data(), ptr + off, len);
        return true;
    }
    if (!JS_IsArray(val)) return false;
    std::int64_t len = 0;
    JS_GetLength(ctx, val, &len);
    out.resize(static_cast<std::size_t>(len));
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue e = JS_GetPropertyUint32(ctx, val, static_cast<std::uint32_t>(i));
        double d = 0;
        const bool ok = JS_IsNumber(e) && JS_ToFloat64(ctx, &d, e) == 0 && std::isfinite(d);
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
        JS_FreeValue(ctx, ab);
        if (!ptr) return false;
        if (taType == JS_TYPED_ARRAY_UINT32) {
            out.resize(len / 4);
            if (len) std::memcpy(out.data(), ptr + off, len);
        } else {
            out.resize(len / 2);
            const auto* src = reinterpret_cast<const std::uint16_t*>(ptr + off);
            for (std::size_t i = 0; i < out.size(); ++i) out[i] = src[i];
        }
        return true;
    }
    if (!JS_IsArray(val)) return false;
    std::int64_t len = 0;
    JS_GetLength(ctx, val, &len);
    out.resize(static_cast<std::size_t>(len));
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue e = JS_GetPropertyUint32(ctx, val, static_cast<std::uint32_t>(i));
        std::uint32_t u = 0;
        const bool ok = JS_IsNumber(e) && JS_ToUint32(ctx, &u, e) == 0;
        JS_FreeValue(ctx, e);
        if (!ok) return false;
        out[static_cast<std::size_t>(i)] = u;
    }
    return true;
}

std::string strProp(JSContext* ctx, JSValueConst obj, const char* key) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    std::string out;
    if (JS_IsString(v)) {
        if (const char* s = JS_ToCString(ctx, v)) { out = s; JS_FreeCString(ctx, s); }
    }
    JS_FreeValue(ctx, v);
    return out;
}

JSValue jsCreateMesh(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = inst && inst->host ? inst->host->ensureStepTx() : nullptr;
    if (!tx) return throwError(ctx, Error{ErrorCode::Unsupported, "createMesh", "render resources not enabled"});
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

    auto res = tx->mesh(std::move(mesh), strProp(ctx, argv[0], "name"));
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::MeshHandle>(res));
}

JSValue jsCreateTexture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = inst && inst->host ? inst->host->ensureStepTx() : nullptr;
    if (!tx) return throwError(ctx, Error{ErrorCode::Unsupported, "createTexture", "render resources not enabled"});
    if (argc < 1 || !JS_IsObject(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "createTexture", "expected texture descriptor"});
    render::TextureData tex;
    JSValue wProp = JS_GetPropertyStr(ctx, argv[0], "width");
    JSValue hProp = JS_GetPropertyStr(ctx, argv[0], "height");
    std::uint32_t w = 0, h = 0;
    const bool okDim = JS_ToUint32(ctx, &w, wProp) == 0 && JS_ToUint32(ctx, &h, hProp) == 0;
    JS_FreeValue(ctx, wProp); JS_FreeValue(ctx, hProp);
    if (!okDim) return throwError(ctx, Error{ErrorCode::InvalidValue, "texture", "width and height required"});
    tex.width = w; tex.height = h;
    if (strProp(ctx, argv[0], "format") == "r8") tex.format = render::PixelFormat::R8;
    JSValue srgb = JS_GetPropertyStr(ctx, argv[0], "srgb");
    if (JS_IsBool(srgb)) tex.srgb = JS_ToBool(ctx, srgb) != 0;
    JS_FreeValue(ctx, srgb);
    JSValue pix = JS_GetPropertyStr(ctx, argv[0], "pixels");
    std::size_t psize = 0;
    const auto* ptr = JS_GetUint8Array(ctx, &psize, pix);
    if (!ptr) {
        JS_FreeValue(ctx, pix);
        return throwError(ctx, Error{ErrorCode::InvalidValue, "texture.pixels", "expected Uint8Array"});
    }
    tex.pixels.assign(ptr, ptr + psize);
    JS_FreeValue(ctx, pix);
    auto res = tx->texture(std::move(tex), strProp(ctx, argv[0], "name"));
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::TextureHandle>(res));
}

JSValue jsCreateMaterial(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = inst && inst->host ? inst->host->ensureStepTx() : nullptr;
    if (!tx) return throwError(ctx, Error{ErrorCode::Unsupported, "createMaterial", "render resources not enabled"});
    render::MaterialData mat;
    if (argc > 0 && JS_IsObject(argv[0])) {
        JSValue bc = JS_GetPropertyStr(ctx, argv[0], "baseColor");
        if (!JS_IsUndefined(bc)) {
            std::vector<float> c;
            if (!readFloatBuf(ctx, bc, c) || c.size() != 4) {
                JS_FreeValue(ctx, bc);
                return throwError(ctx, Error{ErrorCode::InvalidValue, "material.baseColor", "expected [r,g,b,a]"});
            }
            mat.baseColor = {c[0], c[1], c[2], c[3]};
        }
        JS_FreeValue(ctx, bc);
        JSValue bt = JS_GetPropertyStr(ctx, argv[0], "baseTexture");
        if (!JS_IsUndefined(bt) && !JS_IsNull(bt)) {
            auto th = unpackHandle<render::TextureTag>(ctx, bt, "material.baseTexture");
            JS_FreeValue(ctx, bt);
            if (auto* err = std::get_if<Error>(&th)) return throwError(ctx, *err);
            mat.baseTexture = std::get<render::TextureHandle>(th);
        } else JS_FreeValue(ctx, bt);
        double d = 0;
        auto num = [&](const char* k, float& dst) {
            JSValue p = JS_GetPropertyStr(ctx, argv[0], k);
            if (JS_IsNumber(p) && JS_ToFloat64(ctx, &d, p) == 0 && std::isfinite(d)) dst = static_cast<float>(d);
            JS_FreeValue(ctx, p);
        };
        num("metallic", mat.metallic); num("roughness", mat.roughness); num("cutoff", mat.cutoff);
        JSValue unlit = JS_GetPropertyStr(ctx, argv[0], "unlit");
        if (JS_IsBool(unlit)) mat.unlit = JS_ToBool(ctx, unlit) != 0;
        JS_FreeValue(ctx, unlit);
        JSValue ds = JS_GetPropertyStr(ctx, argv[0], "doubleSided");
        if (JS_IsBool(ds)) mat.doubleSided = JS_ToBool(ctx, ds) != 0;
        JS_FreeValue(ctx, ds);
        const std::string alpha = strProp(ctx, argv[0], "alpha");
        if (alpha == "mask") mat.alpha = render::AlphaMode::Mask;
        else if (alpha == "blend") mat.alpha = render::AlphaMode::Blend;
        mat.shader = strProp(ctx, argv[0], "shader");
    }
    const std::string name = (argc > 0 && JS_IsObject(argv[0])) ? strProp(ctx, argv[0], "name") : "";
    auto res = tx->material(std::move(mat), name);
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::MaterialHandle>(res));
}

JSValue jsAssetHandle(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || argc < 1 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "asset", "expected asset key string"});
    const char* s = JS_ToCString(ctx, argv[0]);
    std::string key = s ? s : "";
    if (s) JS_FreeCString(ctx, s);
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
