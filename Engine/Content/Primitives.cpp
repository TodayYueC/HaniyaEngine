#include "Raw.hpp"
#include <haniya/content/Geometry.hpp>
#include <haniya/content/Levels.hpp>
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

// Validated integers beyond 32 bits saturate; the size checks then name the real problem.
std::uint32_t count(double value) { return value >= double(UINT32_MAX) ? UINT32_MAX : std::uint32_t(value); }

Result<Value> strip(const Request& request) {
    const auto& params = request.params;
    auto get = [&](const char* key) { return float(params.at(key)); };
    const auto n = params.at("segments");
    const float length = get("length"), y = get("height");
    if (length <= 0) return invalid("length","expected positive length");
    const Cubic path{{0,y,0}, {get("control1"),y,-length/3}, {get("control2"),y,-2*length/3}, {get("endX"),y,-length}};
    return surface(ribbon(path, get("width"), count(n), request.limit));
}

Result<Value> smooth(const Request& request) {
    const auto* source = std::get_if<ModelAsset>(request.inputs[0]);
    if (!source) return invalid("inputs","expected a model");
    auto model = *source;
    for (auto& part : model.meshes)
        if (auto error = smoothNormals(part.data)) return *error;
    return Value{std::move(model)};
}

Result<Value> addTangents(const Request& request) {
    const auto* source = std::get_if<ModelAsset>(request.inputs[0]);
    if (!source) return invalid("inputs","expected a model");
    auto model = *source;
    for (auto& part : model.meshes)
        if (auto error = computeTangents(part.data)) return *error;
    return Value{std::move(model)};
}

Result<Value> combineModels(const Request& request) {
    auto* a = std::get_if<ModelAsset>(request.inputs[0]);
    auto* b = std::get_if<ModelAsset>(request.inputs[1]);
    if (!a || !b) return invalid("inputs","expected two models");
    auto result = combine(*a,*b);
    if (auto* error = std::get_if<Error>(&result)) return *error;
    return Value{std::get<ModelAsset>(std::move(result))};
}

Result<Value> checker(const Request& request) {
    for (const auto& [name, x] : request.params)
        if (x < 1 || x > UINT32_MAX || std::floor(x) != x) return invalid(name, "expected a positive integer");
    if (auto error = request.limit.check("width", 4 * request.params.at("width") * request.params.at("height"))) return *error;
    ImageAsset image;
    image.sourceFormat = "rgba8";
    image.sourceChannels = 4;
    image.bitDepth = 8;
    auto& t = image.texture;
    t.width = unsigned(request.params.at("width"));
    t.height = unsigned(request.params.at("height"));
    const auto tile = unsigned(request.params.at("tile"));
    t.pixels.resize(std::size_t(t.width) * t.height * 4);
    for (unsigned y = 0; y < t.height; ++y)
        for (unsigned x = 0; x < t.width; ++x) {
            const auto i = (std::size_t(y) * t.width + x) * 4;
            const bool odd = ((x/tile + y/tile + request.seed) & 1) != 0;
            t.pixels[i] = t.pixels[i+1] = t.pixels[i+2] = odd ? 255 : 0;
            t.pixels[i+3] = 255;
        }
    return Value{std::move(image)};
}

Result<Value> levels(const Request& r) {
    const auto* source = std::get_if<ModelAsset>(r.inputs[0]);
    if (!source) return invalid("inputs", "expected a model");
    auto result = *source;
    for (auto& part : result.meshes)
        if (part.data.topology == render::Topology::Triangles) {
            part.data.levelsChosen = true;
            if (auto error = addLevels(part.data, {count(r.params.at("count")), float(r.params.at("ratio")), count(r.params.at("leastTriangles")), count(r.params.at("clusterTriangles"))})) return *error;
        }
    return Value{std::move(result)};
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
        material.textures.push_back({"baseColor",index,Usage::Color,"rgba"});
    }
    return Value{std::move(result)};
}
}

Registry Registry::standard() {
    Registry result;
    auto add = [&](const char* name, Operator op) {
        if (auto error = result.add(name, std::move(op))) throw std::logic_error(error->message);
    };
    {
        Operator op{1, {{"width",1},{"height",1}}, 0, shape};
        op.outputKind = "model"; op.category = "primitives2d";
        op.summary = "Centered XY rectangle facing +Z.";
        op.example = "api.gen.panel{width=2, height=1}";
        add("panel", std::move(op));
    }
    {
        Operator op{1, {{"width",1},{"height",1},{"depth",1}}, 0, shape};
        op.outputKind = "model"; op.category = "primitives3d";
        op.summary = "Centered 3D box with per-face normals and UVs.";
        op.example = "api.gen.box{width=2, height=1, depth=3}";
        add("box", std::move(op));
    }
    {
        Operator op{1, {{"width",1},{"depth",1},{"segmentsX",1},{"segmentsZ",1}}, 0, [](const Request& r) {
            return surface(plane(r.params.at("width"), r.params.at("depth"), count(r.params.at("segmentsX")), count(r.params.at("segmentsZ")), r.limit));
        }};
        op.outputKind = "model"; op.category = "primitives3d";
        op.paramMeta["segmentsX"].integer = true; op.paramMeta["segmentsX"].min = 1; op.paramMeta["segmentsZ"].integer = true; op.paramMeta["segmentsZ"].min = 1;
        op.summary = "Horizontal XZ grid facing +Y.";
        op.example = "gen.plane({ width: 20, depth: 20 })";
        add("plane", std::move(op));
    }
    {
        Operator op{1, {{"radius",0.5},{"segments",32},{"rings",16}}, 0, [](const Request& r) {
            return surface(sphere(r.params.at("radius"), count(r.params.at("segments")), count(r.params.at("rings")), r.limit));
        }};
        op.outputKind = "model"; op.category = "primitives3d";
        op.paramMeta["segments"].integer = true; op.paramMeta["segments"].min = 3; op.paramMeta["rings"].integer = true; op.paramMeta["rings"].min = 2;
        op.summary = "Sphere of latitude rings and longitude segments.";
        op.example = "gen.sphere({ radius: 1, segments: 48, rings: 24 })";
        add("sphere", std::move(op));
    }
    {
        Operator op{1, {{"radiusTop",0.5},{"radiusBottom",0.5},{"height",1},{"segments",32},{"caps",1}}, 0, [](const Request& r) {
            return surface(cylinder(r.params.at("radiusTop"), r.params.at("radiusBottom"), r.params.at("height"), count(r.params.at("segments")), r.params.at("caps") != 0, r.limit));
        }};
        op.outputKind = "model"; op.category = "primitives3d";
        op.paramMeta["segments"].integer = true; op.paramMeta["segments"].min = 3; op.paramMeta["caps"].boolean = true;
        op.summary = "Cylinder along Y; a radius of 0 at one end makes a cone.";
        op.example = "gen.cylinder({ radiusTop: 0, radiusBottom: 1, height: 2 })";
        add("cylinder", std::move(op));
    }
    {
        Operator op{1, {{"radius",0.5},{"height",1},{"segments",32},{"rings",8}}, 0, [](const Request& r) {
            return surface(capsule(r.params.at("radius"), r.params.at("height"), count(r.params.at("segments")), count(r.params.at("rings")), r.limit));
        }};
        op.outputKind = "model"; op.category = "primitives3d";
        op.paramMeta["segments"].integer = true; op.paramMeta["segments"].min = 3; op.paramMeta["rings"].integer = true; op.paramMeta["rings"].min = 1;
        op.summary = "Capsule along Y; height is the straight part between the round ends.";
        op.example = "gen.capsule({ radius: 0.4, height: 1.2 })";
        add("capsule", std::move(op));
    }
    {
        Operator op{1, {{"radius",0.5},{"tube",0.2},{"segments",48},{"tubeSegments",16}}, 0, [](const Request& r) {
            return surface(torus(r.params.at("radius"), r.params.at("tube"), count(r.params.at("segments")), count(r.params.at("tubeSegments")), r.limit));
        }};
        op.outputKind = "model"; op.category = "primitives3d";
        op.paramMeta["segments"].integer = true; op.paramMeta["segments"].min = 3; op.paramMeta["tubeSegments"].integer = true; op.paramMeta["tubeSegments"].min = 3;
        op.summary = "Ring around the Y axis; radius reaches the middle of the tube.";
        op.example = "gen.torus({ radius: 1, tube: 0.25 })";
        add("torus", std::move(op));
    }
    {
        Operator op{1, {{"width",64},{"height",64},{"tile",8}}, 0, checker};
        op.outputKind = "image"; op.category = "texture";
        op.summary = "Procedural RGBA8 checkerboard texture seeded for phase.";
        op.example = "api.gen.checker{width=64, height=64, tile=8}";
        add("checker", std::move(op));
    }
    {
        Operator op{1, {{"count",16},{"ratio",0.5},{"leastTriangles",32},{"clusterTriangles",16384}}, 1, levels};
        op.inputKinds = {"model"}; op.outputKind = "model"; op.category = "mesh";
        for (const char* whole : {"count", "leastTriangles", "clusterTriangles"}) op.paramMeta[whole].integer = true;
        op.paramMeta["count"].min = 0; op.paramMeta["leastTriangles"].min = 1; op.paramMeta["clusterTriangles"].min = 0;
        op.paramMeta["count"].description = "At most this many levels; 0 always draws the full model.";
        op.paramMeta["ratio"].description = "Triangles of each level, of those of the one before; between 0 and 1.";
        op.paramMeta["leastTriangles"].description = "No level has fewer.";
        op.paramMeta["clusterTriangles"].description = "A part with more than twice as many is split into regions of at most this many, each culled and refined by itself; 0 for none.";
        op.summary = "Decides about the levels of detail that are drawn far away. Static models get them by themselves.";
        op.example = "gen.levels(gen.sphere({ radius: 1, segments: 96 }), { count: 4 })";
        add("levels", std::move(op));
    }
    {
        Operator op{1, {}, 2, paint};
        op.inputKinds = {"model", "image"}; op.outputKind = "model"; op.category = "material";
        op.summary = "Bind a color image as baseColor texture on a model.";
        op.example = "box:paint(tiles)";
        add("paint", std::move(op));
    }
    {
        Operator op{1, {{"width",1},{"length",1},{"height",0},{"segments",16},
                        {"control1",0},{"control2",0},{"endX",0}}, 0, strip};
        op.outputKind = "model"; op.category = "modeling";
        op.paramMeta["segments"].integer = true; op.paramMeta["segments"].min = 1;
        op.summary = "Horizontal XZ cubic Bezier ribbon strip facing +Y.";
        op.example = "api.gen.ribbon{length=24, width=3, segments=32, control1=4}";
        add("ribbon", std::move(op));
    }
    {
        Operator op{1, {}, 2, combineModels};
        op.inputKinds = {"model", "model"}; op.outputKind = "model"; op.category = "mesh";
        op.summary = "Combine models into one multi-slot mesh without welding.";
        op.example = "a:combine(b)";
        add("combine", std::move(op));
    }
    {
        Operator op{1, {}, 1, smooth};
        op.inputKinds = {"model"}; op.outputKind = "model"; op.category = "mesh";
        op.summary = "Average vertex normals across matching positions.";
        op.example = "box:smooth()";
        add("smooth", std::move(op));
    }
    {
        Operator op{1, {}, 1, addTangents};
        op.inputKinds = {"model"}; op.outputKind = "model"; op.category = "mesh";
        op.summary = "Compute tangents along the texture u direction for normal maps.";
        op.example = "gen.tangents(gen.sphere({ radius: 1 }))";
        add("tangents", std::move(op));
    }
    {
        Operator op{1, {}, 0, [](const Request& r) { return surface(polygon(r.rings)); }, true};
        op.outputKind = "model"; op.category = "profile";
        op.summary = "Triangulate validated 2D outer contour with optional holes on XY.";
        op.example = "api.gen.polygon{rings={{-1,-1,1,-1,1,1,-1,1}}}";
        add("polygon", std::move(op));
    }
    {
        Operator op{1, {{"depth",1}}, 0, [](const Request& r) -> Result<Value> {
            const float depth = float(r.params.at("depth"));
            if (!(depth > 0)) return invalid("depth","expected positive extrusion");
            return surface(polygon(r.rings,depth));
        }, true};
        op.outputKind = "model"; op.category = "modeling";
        op.summary = "Extrude a 2D contour with optional holes along +Z.";
        op.example = "api.gen.extrude{rings=rings, depth=0.7}";
        add("extrude", std::move(op));
    }
    addRawOperators(result);
    return result;
}

bool Registry::immediate(const Operator& op) {
    return op.file.empty() && !op.inputs && !op.maxInputs && !op.more && op.outputKind == "model" && op.category != "raw";
}
}
