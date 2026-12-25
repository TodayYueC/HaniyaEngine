#include "Internal.hpp"
#include <haniya/content/Levels.hpp>
#include <cmath>
#include <cstring>

namespace haniya::script {
namespace {

bool readIndexBuf(JSContext* ctx, JSValueConst val, std::vector<std::uint32_t>& out) {
    const int taType = JS_GetTypedArrayType(val);
    if (taType == JS_TYPED_ARRAY_UINT32 || taType == JS_TYPED_ARRAY_UINT16) {
        std::size_t off = 0, len = 0, bpe = 0;
        JSValue ab = JS_GetTypedArrayBuffer(ctx, val, &off, &len, &bpe);
        if (JS_IsException(ab)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            return false;
        }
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

bool parseAttrFormat(std::string_view s, render::AttributeFormat& out) noexcept {
    using F = render::AttributeFormat;
    if (s == "f32") { out = F::F32; return true; }
    if (s == "f16") { out = F::F16; return true; }
    if (s == "u8norm") { out = F::U8Norm; return true; }
    if (s == "u16") { out = F::U16; return true; }
    if (s == "u32") { out = F::U32; return true; }
    return false;
}

bool inferAttrFormat(JSValueConst dataVal, render::AttributeFormat& out) noexcept {
    switch (JS_GetTypedArrayType(dataVal)) {
    case JS_TYPED_ARRAY_FLOAT32: out = render::AttributeFormat::F32; return true;
    case JS_TYPED_ARRAY_UINT16: out = render::AttributeFormat::U16; return true;
    case JS_TYPED_ARRAY_UINT32: out = render::AttributeFormat::U32; return true;
    case JS_TYPED_ARRAY_UINT8:
    case JS_TYPED_ARRAY_UINT8C: out = render::AttributeFormat::U8Norm; return true;
    default: return false;
    }
}

Status parseCustomLayoutMesh(JSContext* ctx, JSValueConst obj, render::MeshData& mesh) {
    JSValue layoutVal = JS_GetPropertyStr(ctx, obj, "layout");
    if (!JS_IsObject(layoutVal)) {
        JS_FreeValue(ctx, layoutVal);
        return Error{ErrorCode::InvalidValue, "mesh.layout", "expected layout object"};
    }
    JSValue streamsDef = JS_GetPropertyStr(ctx, layoutVal, "streams");
    if (!JS_IsArray(streamsDef)) {
        JS_FreeValue(ctx, streamsDef);
        JS_FreeValue(ctx, layoutVal);
        return Error{ErrorCode::InvalidValue, "mesh.layout.streams", "expected array of stream descriptors"};
    }
    std::int64_t sLen = 0;
    JS_GetLength(ctx, streamsDef, &sLen);
    mesh.layout.streams.reserve(static_cast<std::size_t>(sLen));
    for (std::int64_t i = 0; i < sLen; ++i) {
        JSValue item = JS_GetPropertyUint32(ctx, streamsDef, static_cast<std::uint32_t>(i));
        std::uint32_t stride = 0;
        auto e = JS_IsObject(item) ? jsOptUint32(ctx, item, "stride", stride, "mesh.layout.streams.stride")
                                   : Error{ErrorCode::InvalidValue, "mesh.layout.streams", "expected object"};
        JS_FreeValue(ctx, item);
        if (e) { JS_FreeValue(ctx, streamsDef); JS_FreeValue(ctx, layoutVal); return e; }
        mesh.layout.streams.push_back({stride});
    }
    JS_FreeValue(ctx, streamsDef);

    JSValue attrsVal = JS_GetPropertyStr(ctx, layoutVal, "attributes");
    if (!JS_IsArray(attrsVal)) {
        JS_FreeValue(ctx, attrsVal);
        JS_FreeValue(ctx, layoutVal);
        return Error{ErrorCode::InvalidValue, "mesh.layout.attributes", "expected array of attributes"};
    }
    std::int64_t aLen = 0;
    JS_GetLength(ctx, attrsVal, &aLen);
    mesh.layout.attributes.reserve(static_cast<std::size_t>(aLen));
    for (std::int64_t i = 0; i < aLen; ++i) {
        JSValue item = JS_GetPropertyUint32(ctx, attrsVal, static_cast<std::uint32_t>(i));
        if (!JS_IsObject(item)) {
            JS_FreeValue(ctx, item); JS_FreeValue(ctx, attrsVal); JS_FreeValue(ctx, layoutVal);
            return Error{ErrorCode::InvalidValue, "mesh.layout.attributes", "expected attribute object"};
        }
        render::VertexAttribute attr;
        std::string fmtStr;
        std::uint32_t comps = 0, streamIdx = 0;
        Status e = jsOptString(ctx, item, "name", attr.name, "mesh.layout.attr.name");
        if (!e) e = jsOptString(ctx, item, "format", fmtStr, "mesh.layout.attr.format");
        if (!e && !parseAttrFormat(fmtStr, attr.format))
            e = Error{ErrorCode::InvalidValue, "mesh.layout.attr.format", "expected f32, f16, u8norm, u16, or u32"};
        if (!e) e = jsOptUint32(ctx, item, "components", comps, "mesh.layout.attr.components");
        if (!e && (comps < 1 || comps > 4))
            e = Error{ErrorCode::InvalidValue, "mesh.layout.attr.components", "expected 1..4"};
        if (!e) e = jsOptUint32(ctx, item, "offset", attr.offset, "mesh.layout.attr.offset");
        if (!e) e = jsOptUint32(ctx, item, "stream", streamIdx, "mesh.layout.attr.stream");
        JS_FreeValue(ctx, item);
        if (e) { JS_FreeValue(ctx, attrsVal); JS_FreeValue(ctx, layoutVal); return e; }
        attr.components = static_cast<std::uint8_t>(comps);
        attr.stream = streamIdx;
        mesh.layout.attributes.push_back(std::move(attr));
    }
    JS_FreeValue(ctx, attrsVal);
    JS_FreeValue(ctx, layoutVal);

    if (auto e = jsOptUint32(ctx, obj, "vertexCount", mesh.vertexCount, "mesh.vertexCount")) return e;
    JSValue streamsVal = JS_GetPropertyStr(ctx, obj, "streams");
    if (!JS_IsArray(streamsVal)) {
        JS_FreeValue(ctx, streamsVal);
        return Error{ErrorCode::InvalidValue, "mesh.streams", "expected array of TypedArray/ArrayBufferView"};
    }
    std::int64_t dLen = 0;
    JS_GetLength(ctx, streamsVal, &dLen);
    mesh.vertexStreams.resize(static_cast<std::size_t>(dLen));
    for (std::int64_t i = 0; i < dLen; ++i) {
        JSValue item = JS_GetPropertyUint32(ctx, streamsVal, static_cast<std::uint32_t>(i));
        const bool ok = jsReadByteView(ctx, item, mesh.vertexStreams[static_cast<std::size_t>(i)]);
        JS_FreeValue(ctx, item);
        if (!ok) {
            JS_FreeValue(ctx, streamsVal);
            return Error{ErrorCode::InvalidValue, "mesh.streams", "each stream must be a TypedArray/ArrayBufferView"};
        }
    }
    JS_FreeValue(ctx, streamsVal);
    return {};
}

Status packAttributesShorthand(JSContext* ctx, JSValueConst attrsObj, render::MeshData& mesh) {
    if (!JS_IsObject(attrsObj))
        return Error{ErrorCode::InvalidValue, "mesh.attributes", "expected record of attribute descriptors"};
    auto addFloatStream = [&](const char* name, std::uint8_t comps, const void* ptr, std::size_t byteLen) {
        const std::uint32_t sIdx = static_cast<std::uint32_t>(mesh.layout.streams.size());
        mesh.layout.streams.push_back({static_cast<std::uint32_t>(comps * sizeof(float))});
        mesh.layout.attributes.push_back({name, render::AttributeFormat::F32, comps, 0, sIdx});
        std::vector<std::uint8_t> bytes(byteLen);
        if (byteLen) std::memcpy(bytes.data(), ptr, byteLen);
        mesh.vertexStreams.push_back(std::move(bytes));
    };
    mesh.vertexCount = static_cast<std::uint32_t>(mesh.positions.size());
    addFloatStream("position", 3, mesh.positions.data(), mesh.positions.size() * sizeof(render::Vec3));
    if (!mesh.normals.empty())
        addFloatStream("normal", 3, mesh.normals.data(), mesh.normals.size() * sizeof(render::Vec3));
    if (!mesh.uvs.empty())
        addFloatStream("uv", 2, mesh.uvs.data(), mesh.uvs.size() * sizeof(render::Vec2));
    if (!mesh.uvs1.empty())
        addFloatStream("uv1", 2, mesh.uvs1.data(), mesh.uvs1.size() * sizeof(render::Vec2));
    if (!mesh.colors.empty())
        addFloatStream("color", 4, mesh.colors.data(), mesh.colors.size() * sizeof(render::Color));
    mesh.positions.clear();
    mesh.normals.clear();
    mesh.uvs.clear();
    mesh.uvs1.clear();
    mesh.colors.clear();

    JSPropertyEnum* props = nullptr;
    std::uint32_t count = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &count, attrsObj, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
        return Error{ErrorCode::InvalidValue, "mesh.attributes", "failed enumerating custom attributes"};
    Status status;
    for (std::uint32_t i = 0; i < count && !status; ++i) {
        const char* ks = JS_AtomToCString(ctx, props[i].atom);
        std::string attrName = ks ? ks : "";
        if (ks) JS_FreeCString(ctx, ks);
        JSValue desc = JS_GetProperty(ctx, attrsObj, props[i].atom);
        if (!JS_IsObject(desc)) {
            JS_FreeValue(ctx, desc);
            status = Error{ErrorCode::InvalidValue, "mesh.attributes." + attrName, "expected attribute descriptor object"};
            break;
        }
        std::uint32_t comps = 0;
        status = jsOptUint32(ctx, desc, "components", comps, "mesh.attributes." + attrName + ".components");
        if (!status && (comps < 1 || comps > 4))
            status = Error{ErrorCode::InvalidValue, "mesh.attributes." + attrName + ".components", "expected 1..4"};
        std::string fmtStr;
        bool hasFmt = false;
        if (!status) status = jsOptString(ctx, desc, "format", fmtStr, "mesh.attributes." + attrName + ".format", &hasFmt);
        JSValue dataVal = JS_GetPropertyStr(ctx, desc, "data");
        render::AttributeFormat fmt = render::AttributeFormat::F32;
        if (!status) {
            if (hasFmt) {
                if (!parseAttrFormat(fmtStr, fmt))
                    status = Error{ErrorCode::InvalidValue, "mesh.attributes." + attrName + ".format",
                                   "expected f32, f16, u8norm, u16, or u32"};
            } else if (!inferAttrFormat(dataVal, fmt)) {
                status = Error{ErrorCode::InvalidValue, "mesh.attributes." + attrName + ".format",
                               "format required when data is not Float32/Uint8/Uint16/Uint32Array"};
            }
        }
        std::vector<std::uint8_t> bytes;
        if (!status && !jsReadByteView(ctx, dataVal, bytes))
            status = Error{ErrorCode::InvalidValue, "mesh.attributes." + attrName + ".data",
                           "expected TypedArray/ArrayBufferView"};
        JS_FreeValue(ctx, dataVal);
        JS_FreeValue(ctx, desc);
        if (!status) {
            const std::uint32_t stride = static_cast<std::uint32_t>(render::componentBytes(fmt) * comps);
            const std::uint32_t sIdx = static_cast<std::uint32_t>(mesh.layout.streams.size());
            mesh.layout.streams.push_back({stride});
            mesh.layout.attributes.push_back({std::move(attrName), fmt, static_cast<std::uint8_t>(comps), 0, sIdx});
            mesh.vertexStreams.push_back(std::move(bytes));
        }
    }
    JS_FreePropertyEnum(ctx, props, count);
    return status;
}

// Index ranges drawn with different materials: MeshInstance.materials[slot].
Status parseSubmeshes(JSContext* ctx, JSValueConst obj, render::MeshData& mesh) {
    JSValue list = JS_GetPropertyStr(ctx, obj, "submeshes");
    if (JS_IsUndefined(list)) return {};
    if (!JS_IsArray(list)) {
        JS_FreeValue(ctx, list);
        return Error{ErrorCode::InvalidValue, "mesh.submeshes", "expected array of { first, count, slot }"};
    }
    std::int64_t len = 0;
    JS_GetLength(ctx, list, &len);
    mesh.submeshes.reserve(static_cast<std::size_t>(len));
    Status err;
    for (std::int64_t i = 0; i < len && !err; ++i) {
        const auto path = "mesh.submeshes[" + std::to_string(i) + "]";
        JSValue item = JS_GetPropertyUint32(ctx, list, static_cast<std::uint32_t>(i));
        render::Submesh part{0, 0, 0};
        if (!JS_IsObject(item)) err = Error{ErrorCode::InvalidValue, path, "expected { first, count, slot }"};
        if (!err) err = jsOptUint32(ctx, item, "first", part.first, path + ".first");
        if (!err) err = jsOptUint32(ctx, item, "count", part.count, path + ".count");
        if (!err) err = jsOptUint32(ctx, item, "slot", part.slot, path + ".slot");
        JS_FreeValue(ctx, item);
        mesh.submeshes.push_back(part);
    }
    JS_FreeValue(ctx, list);
    return err;
}

}  // namespace

bool jsReadFloats(JSContext* ctx, JSValueConst val, std::vector<float>& out) {
    const int taType = JS_GetTypedArrayType(val);
    if (taType == JS_TYPED_ARRAY_FLOAT32) {
        std::size_t off = 0, len = 0, bpe = 0;
        JSValue ab = JS_GetTypedArrayBuffer(ctx, val, &off, &len, &bpe);
        if (JS_IsException(ab)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            return false;
        }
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

bool parseTopology(std::string_view s, render::Topology& out) noexcept {
    if (s == "triangles") { out = render::Topology::Triangles; return true; }
    if (s == "lines") { out = render::Topology::Lines; return true; }
    if (s == "points") { out = render::Topology::Points; return true; }
    return false;
}

Status parseMesh(JSContext* ctx, JSValueConst obj, render::MeshData& mesh) {
    JSValue iProp = JS_GetPropertyStr(ctx, obj, "indices");
    const bool okIdx = readIndexBuf(ctx, iProp, mesh.indices) && !mesh.indices.empty();
    JS_FreeValue(ctx, iProp);
    if (!okIdx) return Error{ErrorCode::InvalidValue, "mesh.indices", "expected Uint32Array/Uint16Array/array"};

    std::string topology = "triangles";
    if (auto e = jsOptString(ctx, obj, "topology", topology, "mesh.topology")) return e;
    if (!parseTopology(topology, mesh.topology))
        return Error{ErrorCode::InvalidValue, "mesh.topology", "expected 'triangles', 'lines' or 'points'"};

    JSValue layoutProp = JS_GetPropertyStr(ctx, obj, "layout");
    const bool hasLayout = !JS_IsUndefined(layoutProp);
    JS_FreeValue(ctx, layoutProp);
    if (hasLayout) {
        if (auto e = parseCustomLayoutMesh(ctx, obj, mesh)) return e;
    } else {
        std::vector<float> pos, norm, uv, col;
        JSValue pProp = JS_GetPropertyStr(ctx, obj, "positions");
        const bool okPos = jsReadFloats(ctx, pProp, pos) && !pos.empty() && (pos.size() % 3 == 0);
        JS_FreeValue(ctx, pProp);
        if (!okPos) return Error{ErrorCode::InvalidValue, "mesh.positions", "expected Float32Array/array of length 3*N"};
        mesh.positions.resize(pos.size() / 3);
        for (std::size_t i = 0; i < mesh.positions.size(); ++i)
            mesh.positions[i] = {pos[i * 3], pos[i * 3 + 1], pos[i * 3 + 2]};

        JSValue nProp = JS_GetPropertyStr(ctx, obj, "normals");
        if (!JS_IsUndefined(nProp)) {
            if (!jsReadFloats(ctx, nProp, norm) || norm.size() != pos.size()) {
                JS_FreeValue(ctx, nProp);
                return Error{ErrorCode::InvalidValue, "mesh.normals", "expected 3*N floats"};
            }
            mesh.normals.resize(norm.size() / 3);
            for (std::size_t i = 0; i < mesh.normals.size(); ++i)
                mesh.normals[i] = {norm[i * 3], norm[i * 3 + 1], norm[i * 3 + 2]};
        }
        JS_FreeValue(ctx, nProp);

        for (const auto& [key, out] : {std::pair{"uvs", &mesh.uvs}, std::pair{"uvs1", &mesh.uvs1}}) {
            JSValue uProp = JS_GetPropertyStr(ctx, obj, key);
            if (!JS_IsUndefined(uProp)) {
                if (!jsReadFloats(ctx, uProp, uv) || uv.size() != mesh.positions.size() * 2) {
                    JS_FreeValue(ctx, uProp);
                    return Error{ErrorCode::InvalidValue, std::string("mesh.") + key, "expected 2*N floats"};
                }
                out->resize(uv.size() / 2);
                for (std::size_t i = 0; i < out->size(); ++i) (*out)[i] = {uv[i * 2], uv[i * 2 + 1]};
            }
            JS_FreeValue(ctx, uProp);
        }

        JSValue cProp = JS_GetPropertyStr(ctx, obj, "colors");
        if (!JS_IsUndefined(cProp)) {
            if (!jsReadFloats(ctx, cProp, col) || col.size() != mesh.positions.size() * 4) {
                JS_FreeValue(ctx, cProp);
                return Error{ErrorCode::InvalidValue, "mesh.colors", "expected 4*N floats"};
            }
            mesh.colors.resize(col.size() / 4);
            for (std::size_t i = 0; i < mesh.colors.size(); ++i)
                mesh.colors[i] = {col[i * 4], col[i * 4 + 1], col[i * 4 + 2], col[i * 4 + 3]};
        }
        JS_FreeValue(ctx, cProp);

        JSValue tProp = JS_GetPropertyStr(ctx, obj, "tangents");
        if (!JS_IsUndefined(tProp)) {
            std::vector<float> tan;
            if (!jsReadFloats(ctx, tProp, tan) || tan.size() != mesh.positions.size() * 4) {
                JS_FreeValue(ctx, tProp);
                return Error{ErrorCode::InvalidValue, "mesh.tangents", "expected 4*N floats (x, y, z, handedness)"};
            }
            mesh.tangents.resize(tan.size() / 4);
            for (std::size_t i = 0; i < mesh.tangents.size(); ++i)
                mesh.tangents[i] = {tan[i * 4], tan[i * 4 + 1], tan[i * 4 + 2], tan[i * 4 + 3]};
        }
        JS_FreeValue(ctx, tProp);

        JSValue attrsProp = JS_GetPropertyStr(ctx, obj, "attributes");
        if (!JS_IsUndefined(attrsProp)) {
            auto e = packAttributesShorthand(ctx, attrsProp, mesh);
            JS_FreeValue(ctx, attrsProp);
            if (e) return e;
        } else {
            JS_FreeValue(ctx, attrsProp);
        }
    }

    if (auto e = parseSubmeshes(ctx, obj, mesh)) return e;
    return parseBends(ctx, obj, mesh);
}

JSValue jsCreateMesh(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "createMesh");
    if (!tx) return JS_EXCEPTION;
    if (argc < 1 || !JS_IsObject(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "createMesh", "expected mesh descriptor"});
    render::MeshData mesh;
    if (auto e = parseMesh(ctx, argv[0], mesh)) return throwError(ctx, *e);
    std::string name;
    if (auto e = jsOptString(ctx, argv[0], "name", name, "mesh.name")) return throwError(ctx, *e);
    bool levels = false;
    if (auto e = jsOptBool(ctx, argv[0], "levels", levels, "mesh.levels")) return throwError(ctx, *e);
    if (levels) {
        if (auto e = render::validate(mesh)) return throwError(ctx, *e);
        if (auto e = content::addLevels(mesh)) return throwError(ctx, *e);
    }
    auto res = tx->mesh(std::move(mesh), std::move(name));
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::MeshHandle>(res));
}

JSValue jsUpdateMesh(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "updateMesh");
    if (!tx) return JS_EXCEPTION;
    if (argc < 2 || !JS_IsObject(argv[1]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "updateMesh", "expected (handle, patch)"});
    auto mh = unpackHandle<render::MeshTag>(ctx, argv[0], "updateMesh.handle");
    if (auto* err = std::get_if<Error>(&mh)) return throwError(ctx, *err);
    const auto handle = std::get<render::MeshHandle>(mh);

    auto parsePatch = [&](const char* key, bool allowStream, bool& present, std::uint32_t& offset,
                          std::uint32_t& stream, std::vector<std::uint8_t>& bytes) -> Status {
        const std::string base = std::string("updateMesh.") + key;
        JSValue prop = JS_GetPropertyStr(ctx, argv[1], key);
        if (JS_IsUndefined(prop)) { JS_FreeValue(ctx, prop); return {}; }
        if (!JS_IsObject(prop)) {
            JS_FreeValue(ctx, prop);
            return Error{ErrorCode::InvalidValue, base,
                         allowStream ? "expected { offset, data, stream? }" : "expected { offset, data }"};
        }
        Status e = jsOptUint32(ctx, prop, "offset", offset, base + ".offset");
        if (!e && allowStream) e = jsOptUint32(ctx, prop, "stream", stream, base + ".stream");
        JSValue dataProp = JS_GetPropertyStr(ctx, prop, "data");
        if (!e && !jsReadByteView(ctx, dataProp, bytes))
            e = Error{ErrorCode::InvalidValue, base + ".data", "expected TypedArray/ArrayBufferView"};
        JS_FreeValue(ctx, dataProp);
        JS_FreeValue(ctx, prop);
        if (e) return e;
        present = true;
        return {};
    };
    bool hasVerts = false, hasIdx = false;
    std::uint32_t vOff = 0, vStream = 0, iOff = 0, unusedStream = 0;
    std::vector<std::uint8_t> vBytes, iBytes;
    if (auto e = parsePatch("vertices", true, hasVerts, vOff, vStream, vBytes)) return throwError(ctx, *e);
    if (auto e = parsePatch("indices", false, hasIdx, iOff, unusedStream, iBytes)) return throwError(ctx, *e);
    if (hasVerts)
        if (auto err = tx->updateVertices(handle, vOff, std::as_bytes(std::span(vBytes)), vStream))
            return throwError(ctx, *err);
    if (hasIdx)
        if (auto err = tx->updateIndices(handle, iOff, std::as_bytes(std::span(iBytes))))
            return throwError(ctx, *err);
    return JS_UNDEFINED;
}

}  // namespace haniya::script
