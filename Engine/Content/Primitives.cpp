#include <haniya/content/Graph.hpp>
#include <haniya/content/Geometry.hpp>
#include <cmath>
#include <stdexcept>

namespace haniya::content {
namespace {
using base::Vec3;
Error invalid(std::string field, std::string text) {
    return {ErrorCode::InvalidValue, std::move(field), std::move(text)};
}

// Face vectors are half edges. Their cross product points outwards.
void face(render::MeshData& mesh, Vec3 center, Vec3 u, Vec3 v, Vec3 normal) {
    const auto first = std::uint32_t(mesh.positions.size());
    mesh.positions.insert(mesh.positions.end(), {center-u-v,center+u-v,center+u+v,center-u+v});
    mesh.normals.insert(mesh.normals.end(), 4, normal);
    mesh.uvs.insert(mesh.uvs.end(), {{0,1},{1,1},{1,0},{0,0}});
    for (unsigned i : {0u,1u,2u,0u,2u,3u}) mesh.indices.push_back(first+i);
}

Result<Value> shape(const Request& r) {
    for (const auto& [name, x] : r.params)
        if (x < 1e-6 || x > 1e6) return invalid(name, "dimension must be in [1e-6,1e6]");
    const Vec3 x{float(r.params.at("width")*.5),0,0};
    const Vec3 y{0,float(r.params.at("height")*.5),0};
    ModelAsset model;
    MeshAsset part;
    part.key = "mesh/body";
    part.name = "body";
    part.materials.push_back(0);
    auto& mesh = part.data;
    if (r.params.contains("depth")) {
        const Vec3 z{0,0,float(r.params.at("depth")*.5)};
        face(mesh, z, x, y, {0,0,1});
        face(mesh,-z,-x, y, {0,0,-1});
        face(mesh, x,-z, y, {1,0,0});
        face(mesh,-x, z, y, {-1,0,0});
        face(mesh, y, x,-z, {0,1,0});
        face(mesh,-y, x, z, {0,-1,0});
    } else face(mesh, {}, x, y, {0,0,1});
    model.meshes.push_back(std::move(part));
    model.materials.push_back({"material/surface","surface",{},{}});
    model.nodes.push_back({"node/body","body",-1,{},{0}});
    if (auto error = normalize(model)) return *error;
    return Value{std::move(model)};
}

Result<Value> surface(Result<render::MeshData> result) {
    if (auto* error = std::get_if<Error>(&result)) return *error;
    ModelAsset model;
    model.meshes.push_back({"mesh/body","body",std::get<render::MeshData>(std::move(result)),{0}});
    model.materials.push_back({"material/surface","surface",{},{}});
    model.nodes.push_back({"node/body","body",-1,{},{0}});
    if (auto error = normalize(model)) return *error;
    return Value{std::move(model)};
}

Result<Value> strip(const Request& request) {
    const auto& params = request.params;
    auto get = [&](const char* key) { return float(params.at(key)); };
    const auto n = params.at("segments");
    if (n < 1 || n > 65536 || n != std::floor(n)) return invalid("segments","expected integer in [1,65536]");
    const float length = get("length"), y = get("height");
    if (length <= 0) return invalid("length","expected positive length");
    const Cubic path{{0,y,0}, {get("control1"),y,-length/3}, {get("control2"),y,-2*length/3}, {get("endX"),y,-length}};
    return surface(ribbon(path, get("width"), unsigned(n)));
}

Result<Value> smooth(const Request& request) {
    const auto* source = std::get_if<ModelAsset>(request.inputs[0]);
    if (!source) return invalid("inputs","expected a model");
    auto model = *source;
    for (auto& part : model.meshes)
        if (auto error = smoothNormals(part.data)) return *error;
    return Value{std::move(model)};
}

Result<Value> merge(const Request& request) {
    auto* a = std::get_if<ModelAsset>(request.inputs[0]);
    auto* b = std::get_if<ModelAsset>(request.inputs[1]);
    if (!a || !b) return invalid("inputs","expected two models");
    auto result = combine(*a,*b);
    if (auto* error = std::get_if<Error>(&result)) return *error;
    return Value{std::get<ModelAsset>(std::move(result))};
}

Result<Value> checker(const Request& request) {
    for (const auto& [name, x] : request.params)
        if (x < 1 || x > 2048 || std::floor(x) != x) return invalid(name, "expected integer in [1,2048]");
    ImageAsset image;
    image.sourceFormat = "rgba8";
    image.sourceChannels = 4;
    image.bitDepth = 8;
    auto& t = image.texture;
    t.width = unsigned(request.params.at("width"));
    t.height = unsigned(request.params.at("height"));
    const auto tile = unsigned(request.params.at("tile"));
    t.pixels.resize(t.width * t.height * 4);
    for (unsigned y = 0; y < t.height; ++y)
        for (unsigned x = 0; x < t.width; ++x) {
            const unsigned i = (y * t.width + x) * 4;
            const bool odd = ((x/tile + y/tile + request.seed) & 1) != 0;
            t.pixels[i] = t.pixels[i+1] = t.pixels[i+2] = odd ? 255 : 0;
            t.pixels[i+3] = 255;
        }
    return Value{std::move(image)};
}

Result<Value> paint(const Request& r) {
    const auto* source = std::get_if<ModelAsset>(r.inputs[0]);
    const auto* image = std::get_if<ImageAsset>(r.inputs[1]);
    if (!source || !image || image->usage != Usage::Color) return invalid("inputs", "expected model, color image");
    for (const auto& mesh : source->meshes)
        if (mesh.data.uvs.empty()) return invalid(mesh.key, "missing UV coordinates");
    auto result = *source;
    const auto index = std::uint32_t(result.images.size());
    result.images.push_back(*image);
    for (auto& material : result.materials) {
        std::erase_if(material.textures, [](const auto& slot) { return slot.role == "baseColor"; });
        material.textures.push_back({"baseColor",index,Usage::Color,"rgba",0});
    }
    return Value{std::move(result)};
}
}

Registry Registry::standard() {
    Registry result;
    auto add = [&](const char* name, Operator op) {
        if (auto error = result.add(name,std::move(op))) throw std::logic_error(error->message);
    };
    add("panel", {1, {{"width",1},{"height",1}}, 0, shape});
    add("box", {1, {{"width",1},{"height",1},{"depth",1}}, 0, shape});
    add("checker", {1, {{"width",64},{"height",64},{"tile",8}}, 0, checker});
    add("paint", {1, {}, 2, paint});
    add("ribbon", {1, {{"width",1},{"length",1},{"height",0},{"segments",16},
                       {"control1",0},{"control2",0},{"endX",0}}, 0, strip});
    add("combine", {1, {}, 2, merge});
    add("smooth", {1, {}, 1, smooth});
    add("polygon", {1, {}, 0, [](const Request& r) { return surface(polygon(r.rings)); }, true});
    add("extrude", {1, {{"depth",1}}, 0, [](const Request& r) -> Result<Value> {
        const float depth = float(r.params.at("depth"));
        if (!(depth > 0)) return invalid("depth","expected positive extrusion");
        return surface(polygon(r.rings,depth));
    }, true});
    return result;
}
}
