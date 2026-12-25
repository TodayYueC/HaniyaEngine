// ctx.readMesh, ctx.readData, ctx.readText and generator.readModel: the geometry of meshes that exist, whoever made them, as the plain arrays that
// createMesh, gen.mesh and geometry.* take.
#include "Internal.hpp"
#include <haniya/base/Utf8.hpp>

namespace haniya::script {
namespace {
std::string_view formatName(render::AttributeFormat f) {
    using F = render::AttributeFormat;
    return f == F::F32 ? "f32" : f == F::F16 ? "f16" : f == F::U8Norm ? "u8norm" : f == F::U16 ? "u16" : "u32";
}
JSTypedArrayEnum arrayOf(render::AttributeFormat f) {
    using F = render::AttributeFormat;
    return f == F::F32 ? JS_TYPED_ARRAY_FLOAT32 : f == F::U8Norm ? JS_TYPED_ARRAY_UINT8 : f == F::U32 ? JS_TYPED_ARRAY_UINT32 : JS_TYPED_ARRAY_UINT16;
}

// A mesh with a layout of its own, as createMesh takes it with "attributes": what the engine knows as floats, the rest as it is.
JSValue laidOut(JSContext* ctx, const render::MeshData& mesh) {
    const auto count = render::vertexCount(mesh);
    render::MeshData plain;
    plain.indices = mesh.indices;
    plain.submeshes = mesh.submeshes;
    plain.topology = mesh.topology;
    plain.skin = mesh.skin, plain.morphs = mesh.morphs;
    for (std::uint32_t i = 0; i < count; ++i) plain.positions.push_back(render::vertexPosition(mesh, i));
    JSValue others = JS_NewObject(ctx);
    for (const auto& a : mesh.layout.attributes) {
        const auto known = [&](std::string_view name, std::string_view custom, int components) { return (a.name == name || a.name == custom) && a.components == components; };
        const auto all = [&](auto&& store) { for (std::uint32_t i = 0; i < count; ++i) store(render::attributeValue(mesh, a, i)); };
        if (known("position", "aPosition", 3)) continue;
        if (known("normal", "aNormal", 3)) all([&](const auto& v) { plain.normals.push_back({v[0], v[1], v[2]}); });
        else if (known("uv", "aUV", 2)) all([&](const auto& v) { plain.uvs.push_back({v[0], v[1]}); });
        else if (known("uv1", "aUV1", 2)) all([&](const auto& v) { plain.uvs1.push_back({v[0], v[1]}); });
        else if (known("color", "aColor", 4)) all([&](const auto& v) { plain.colors.push_back({v[0], v[1], v[2], v[3]}); });
        else {
            const auto size = render::componentBytes(a.format) * a.components;
            const auto stride = mesh.layout.streams[a.stream].stride;
            std::vector<std::uint8_t> bytes;
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto* from = mesh.vertexStreams[a.stream].data() + std::size_t(i) * stride + a.offset;
                bytes.insert(bytes.end(), from, from + size);
            }
            JSValue each = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, each, "data", jsNewTypedArray(ctx, arrayOf(a.format), bytes.data(), bytes.size()));
            const auto format = formatName(a.format);
            JS_SetPropertyStr(ctx, each, "format", JS_NewStringLen(ctx, format.data(), format.size()));
            JS_SetPropertyStr(ctx, each, "components", JS_NewUint32(ctx, a.components));
            JS_SetPropertyStr(ctx, others, a.name.c_str(), each);
        }
    }
    JSValue out = meshObject(ctx, plain);
    JS_SetPropertyStr(ctx, out, "attributes", others);
    return out;
}
JSValue readable(JSContext* ctx, const render::MeshData& mesh) { return mesh.layout.empty() ? meshObject(ctx, mesh) : laidOut(ctx, mesh); }

template <class List, class Make> JSValue array(JSContext* ctx, const List& list, Make&& make) {
    JSValue out = JS_NewArray(ctx);
    for (std::size_t i = 0; i < list.size(); ++i) JS_SetPropertyUint32(ctx, out, std::uint32_t(i), make(list[i]));
    return out;
}
void put(JSContext* ctx, JSValue to, const char* key, const std::string& text) { JS_SetPropertyStr(ctx, to, key, JS_NewStringLen(ctx, text.data(), text.size())); }
}  // namespace

JSValue jsReadMesh(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto handle = unpackHandle<render::MeshTag>(ctx, argc ? argv[0] : JS_UNDEFINED, "readMesh");
    if (auto* e = std::get_if<Error>(&handle)) return throwError(ctx, *e);
    const auto* mesh = inst->host->services.resources->mesh(std::get<render::MeshHandle>(handle));
    if (!mesh) return throwError(ctx, Error{ErrorCode::StaleHandle, "readMesh", "the mesh was released, or was made in this step and can be read from the next one on"});
    return readable(ctx, *mesh);
}

// readData, or readText when asked for text.
JSValue jsReadData(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int text) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto key = argc ? assetKeyOf(ctx, argv[0]) : std::string{};
    if (key.empty()) return throwError(ctx, Error{ErrorCode::InvalidValue, text ? "readText" : "readData", "expected what defineAsset returned, or its key"});
    const auto value = inst->contentGraph ? inst->contentGraph->products().find(key) : decltype(inst->contentGraph->products().end()){};
    if (!inst->contentGraph || value == inst->contentGraph->products().end() || value->second.internal) return throwError(ctx, noAsset(*inst, key));
    const auto* data = std::get_if<content::DataAsset>(value->second.value.get());
    if (!data) return throwError(ctx, Error{ErrorCode::InvalidValue, key, "is " + std::string(content::valueKind(*value->second.value)) + " content; only gen.data and asset.data make what can be read like this"});
    if (text) {
        const std::string_view all(reinterpret_cast<const char*>(data->bytes.data()), data->bytes.size());
        const std::size_t from = all.starts_with("\xEF\xBB\xBF") ? 3 : 0;  // Some editors mark UTF-8 like this.
        for (std::size_t at = from; at < all.size();)
            if (!base::decodeUtf8(all, at))
                return throwError(ctx, Error{ErrorCode::InvalidValue, key, "is not text in UTF-8 (byte " + std::to_string(at) + "); save the file as UTF-8, or use readData"});
        return JS_NewStringLen(ctx, all.data() + from, all.size() - from);
    }
    return jsNewTypedArray(ctx, JS_TYPED_ARRAY_UINT8, data->bytes.data(), data->bytes.size());
}

JSValue modelGeometry(JSContext* ctx, const content::ModelAsset& model) {
    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "nodes", modelNodes(ctx, model));
    JS_SetPropertyStr(ctx, out, "meshes", array(ctx, model.meshes, [&](const auto& m) {
        JSValue each = JS_NewObject(ctx);
        put(ctx, each, "key", m.key);
        put(ctx, each, "name", m.name);
        JS_SetPropertyStr(ctx, each, "mesh", readable(ctx, m.data));
        JS_SetPropertyStr(ctx, each, "materials", array(ctx, m.materials, [&](std::uint32_t i) {
            const auto& name = model.materials[i].name;
            return JS_NewStringLen(ctx, name.data(), name.size());
        }));
        return each;
    }));
    JS_SetPropertyStr(ctx, out, "bounds", modelBounds(ctx, model));
    modelRig(ctx, model, out);
    return out;
}
}  // namespace haniya::script
