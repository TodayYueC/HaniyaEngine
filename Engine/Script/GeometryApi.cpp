// geometry.*: meshes as plain objects of TypedArrays, made and changed outside the content graph.
#include "Internal.hpp"
#include <cmath>
#include <limits>

namespace haniya::script {
namespace {

JSValue meshObject(JSContext* ctx, const render::MeshData& mesh) {
    JSValue out = JS_NewObject(ctx);
    const auto put = [&](const char* key, const auto& values, JSTypedArrayEnum type = JS_TYPED_ARRAY_FLOAT32) {
        if (values.empty()) return;
        JS_SetPropertyStr(ctx, out, key, jsNewTypedArray(ctx, type, values.data(), values.size() * sizeof(values[0])));
    };
    put("positions", mesh.positions);
    put("normals", mesh.normals);
    put("uvs", mesh.uvs);
    put("uvs1", mesh.uvs1);
    put("colors", mesh.colors);
    put("tangents", mesh.tangents);
    put("indices", mesh.indices, JS_TYPED_ARRAY_UINT32);
    if (mesh.topology != render::Topology::Triangles)
        JS_SetPropertyStr(ctx, out, "topology", JS_NewString(ctx, mesh.topology == render::Topology::Lines ? "lines" : "points"));
    if (!mesh.submeshes.empty()) {
        JSValue list = JS_NewArray(ctx);
        for (std::size_t i = 0; i < mesh.submeshes.size(); ++i) {
            JSValue part = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, part, "first", JS_NewUint32(ctx, mesh.submeshes[i].first));
            JS_SetPropertyStr(ctx, part, "count", JS_NewUint32(ctx, mesh.submeshes[i].count));
            JS_SetPropertyStr(ctx, part, "slot", JS_NewUint32(ctx, mesh.submeshes[i].slot));
            JS_SetPropertyUint32(ctx, list, static_cast<std::uint32_t>(i), part);
        }
        JS_SetPropertyStr(ctx, out, "submeshes", list);
    }
    return out;
}

JSValue meshResult(JSContext* ctx, const Result<render::MeshData>& mesh) {
    if (auto* err = std::get_if<Error>(&mesh)) return throwError(ctx, *err);
    return meshObject(ctx, std::get<render::MeshData>(mesh));
}

Result<render::MeshData> meshOf(JSContext* ctx, JSValueConst v) {
    if (!JS_IsObject(v)) return Error{ErrorCode::InvalidValue, "mesh", "expected a mesh with positions and indices"};
    render::MeshData mesh;
    if (auto err = parseMesh(ctx, v, mesh)) return *err;
    if (auto err = render::validate(mesh)) return *err;
    return mesh;
}

// A script holds the result, so its memory is what counts.
content::ByteLimit limitOf(const Instance& inst) { return {inst.host->budget.memory, "limits.scriptMemoryMiB"}; }

JSValue jsGenerate(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto name = jsReadString(ctx, argv[0]);
    const auto& registry = inst->host->registry;
    content::Node node;
    node.key = "mesh";
    node.op = name;
    node.location = "geometry." + name;
    if (!JS_IsObject(argv[1])) return throwError(ctx, Error{ErrorCode::InvalidValue, node.location, "expected params object"});
    if (auto err = readOperatorParams(ctx, argv[1], node.location, registry.operators().at(name), node)) return throwError(ctx, *err);
    content::Graph graph("geometry", limitOf(*inst));
    if (auto err = graph.update(registry, std::span(&node, 1))) return throwError(ctx, *err);
    const auto& model = std::get<content::ModelAsset>(*graph.products().at("mesh").value);
    if (model.meshes.size() != 1)
        return throwError(ctx, Error{ErrorCode::Unsupported, node.location, "makes " + std::to_string(model.meshes.size()) + " meshes; use gen." + name});
    return meshObject(ctx, model.meshes[0].data);
}

JSValue jsMerge(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    if (!JS_IsArray(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, "geometry.merge", "expected an array of meshes"});
    std::int64_t len = 0;
    JS_GetLength(ctx, argv[0], &len);
    std::vector<render::MeshData> parts;
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue item = JS_GetPropertyUint32(ctx, argv[0], static_cast<std::uint32_t>(i));
        auto mesh = meshOf(ctx, item);
        JS_FreeValue(ctx, item);
        if (auto* err = std::get_if<Error>(&mesh))
            return throwError(ctx, Error{err->code, "geometry.merge[" + std::to_string(i) + "]/" + err->path, err->message});
        parts.push_back(std::get<render::MeshData>(std::move(mesh)));
    }
    return meshResult(ctx, content::merge(parts, JS_ToBool(ctx, argv[1]) != 0));
}

JSValue changed(JSContext* ctx, JSValueConst v, const std::function<Status(render::MeshData&)>& change) {
    auto mesh = meshOf(ctx, v);
    if (auto* m = std::get_if<render::MeshData>(&mesh)) {
        if (!m->layout.empty())
            return throwError(ctx, Error{ErrorCode::InvalidValue, "mesh.layout", "geometry works on plain positions, normals, uvs, colors and tangents"});
        if (auto err = change(*m)) return throwError(ctx, *err);
    }
    return meshResult(ctx, mesh);
}

JSValue jsNormals(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    return changed(ctx, argv[0], [](render::MeshData& m) {
        m.normals.clear();
        m.tangents.clear();
        return render::computeNormals(m);
    });
}

JSValue jsTangents(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    return changed(ctx, argv[0], [](render::MeshData& m) { return content::computeTangents(m); });
}

JSValue jsTransform(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    float m[16]{};
    if (!JS_IsArray(argv[1]) || !jsReadFloatArray(ctx, argv[1], m, 16))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "geometry.transform", "expected a transform or a Mat4"});
    return changed(ctx, argv[0], [&](render::MeshData& mesh) -> Status {
        const base::Affine affine{{{{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}}}, {m[12], m[13], m[14]}};
        const auto inverse = affine.inverse();
        if (!inverse) return Error{ErrorCode::InvalidValue, "geometry.transform", "the transform cannot be inverted"};
        const bool mirrored = affine.determinant() < 0;
        const auto unit = [](base::Vec3 v) {
            const float length = base::length(v);
            return length > 0 ? v * (1 / length) : v;
        };
        for (auto& p : mesh.positions) p = affine.point(p);
        for (auto& n : mesh.normals)  // By the inverse transpose, so uneven scales keep them upright.
            n = unit({base::dot(inverse->axis[0], n), base::dot(inverse->axis[1], n), base::dot(inverse->axis[2], n)});
        for (auto& t : mesh.tangents) {
            const auto d = unit(affine.direction({t.x, t.y, t.z}));
            t = {d.x, d.y, d.z, mirrored ? -t.w : t.w};
        }
        if (mirrored && mesh.topology == render::Topology::Triangles)
            for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
        return {};
    });
}

// raycast(mesh, origin, direction, maxDistance, backFaces)
JSValue jsRaycast(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto mesh = meshOf(ctx, argv[0]);
    if (auto* err = std::get_if<Error>(&mesh)) return throwError(ctx, *err);
    float o[3]{}, d[3]{};
    double limit = 0;
    if (!jsReadFloatArray(ctx, argv[1], o, 3) || !jsReadFloatArray(ctx, argv[2], d, 3) || JS_ToFloat64(ctx, &limit, argv[3]) != 0)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "geometry.raycast", "expected a ray with a finite origin and direction"});
    auto result = content::raycast(std::get<render::MeshData>(mesh), {o[0], o[1], o[2]}, {d[0], d[1], d[2]}, float(limit), JS_ToBool(ctx, argv[4]) != 0);
    if (auto* err = std::get_if<Error>(&result)) return throwError(ctx, *err);
    const auto& hit = std::get<std::optional<content::RayHit>>(result);
    if (!hit) return JS_NULL;
    JSValue out = JS_NewObject(ctx);
    const auto list = [&](const char* key, std::initializer_list<float> values) {
        JSValue array = JS_NewArray(ctx);
        std::uint32_t i = 0;
        for (float v : values) JS_SetPropertyUint32(ctx, array, i++, JS_NewFloat64(ctx, v));
        JS_SetPropertyStr(ctx, out, key, array);
    };
    JS_SetPropertyStr(ctx, out, "distance", JS_NewFloat64(ctx, hit->distance));
    list("point", {hit->point.x, hit->point.y, hit->point.z});
    list("normal", {hit->normal.x, hit->normal.y, hit->normal.z});
    list("uv", {hit->uv.x, hit->uv.y});
    list("weights", {hit->weights[0], hit->weights[1], hit->weights[2]});
    JS_SetPropertyStr(ctx, out, "triangle", JS_NewUint32(ctx, hit->triangle));
    return out;
}

}  // namespace

void attachGeometryNatives(JSContext* ctx, JSValue native, Instance& inst) {
    JSValue names = JS_NewArray(ctx);
    std::uint32_t count = 0;
    for (const auto& [name, op] : inst.host->registry.operators())
        if (content::Registry::immediate(op)) JS_SetPropertyUint32(ctx, names, count++, JS_NewStringLen(ctx, name.data(), name.size()));
    JS_SetPropertyStr(ctx, native, "generators", names);
    JS_SetPropertyStr(ctx, native, "generate", JS_NewCFunction(ctx, jsGenerate, "generate", 2));
    JS_SetPropertyStr(ctx, native, "merge", JS_NewCFunction(ctx, jsMerge, "merge", 2));
    JS_SetPropertyStr(ctx, native, "normals", JS_NewCFunction(ctx, jsNormals, "normals", 1));
    JS_SetPropertyStr(ctx, native, "tangents", JS_NewCFunction(ctx, jsTangents, "tangents", 1));
    JS_SetPropertyStr(ctx, native, "transform", JS_NewCFunction(ctx, jsTransform, "transform", 2));
    JS_SetPropertyStr(ctx, native, "raycast", JS_NewCFunction(ctx, jsRaycast, "raycast", 5));
}

}  // namespace haniya::script
