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

Result<Value> rawMesh(const Request& r) {
    const auto positions = r.array("positions");
    const auto indices = r.array("indices");
    if (positions.empty() || positions.size() % 3 != 0)
        return invalid("positions", "expected non-empty flat array of x,y,z triples");
    const auto count = positions.size() / 3;
    render::MeshData m;
    m.positions.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        m.positions.push_back({float(positions[3*i]), float(positions[3*i+1]), float(positions[3*i+2])});
    const auto normals = r.array("normals");
    if (!normals.empty()) {
        if (normals.size() != count * 3) return invalid("normals", "expected 3 floats per vertex");
        m.normals.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            m.normals.push_back({float(normals[3*i]), float(normals[3*i+1]), float(normals[3*i+2])});
    }
    const auto uvs = r.array("uvs");
    if (!uvs.empty()) {
        if (uvs.size() != count * 2) return invalid("uvs", "expected 2 floats per vertex");
        m.uvs.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            m.uvs.push_back({float(uvs[2*i]), float(uvs[2*i+1])});
    }
    const auto colors = r.array("colors");
    if (!colors.empty()) {
        if (colors.size() != count * 4) return invalid("colors", "expected 4 floats per vertex");
        m.colors.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            m.colors.push_back({float(colors[4*i]), float(colors[4*i+1]), float(colors[4*i+2]), float(colors[4*i+3])});
    }
    const auto tangents = r.array("tangents");
    if (!tangents.empty()) {
        if (tangents.size() != count * 4) return invalid("tangents", "expected 4 floats per vertex");
        m.tangents.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            m.tangents.push_back({float(tangents[4*i]), float(tangents[4*i+1]), float(tangents[4*i+2]), float(tangents[4*i+3])});
    }
    if (indices.empty() || indices.size() % 3 != 0)
        return invalid("indices", "expected non-empty multiple of 3 triangle indices");
    m.indices.reserve(indices.size());
    for (std::size_t i = 0; i < indices.size(); ++i) {
        const double v = indices[i];
        if (v < 0 || v >= double(count) || v != std::floor(v))
            return Error{ErrorCode::OutOfRange, "indices[" + std::to_string(i) + "]", "index out of range"};
        m.indices.push_back(std::uint32_t(v));
    }
    const auto submeshes = r.array("submeshes");
    std::uint32_t maxSlot = 0;
    if (!submeshes.empty()) {
        if (submeshes.size() % 3 != 0) return invalid("submeshes", "expected triples of first, count, slot");
        // Slots get a placeholder material each; more slots than triangles can never be drawn.
        const double slotLimit = double(std::max<std::size_t>(8, indices.size() / 3));
        for (std::size_t i = 0; i < submeshes.size(); i += 3) {
            const double f = submeshes[i], c = submeshes[i+1], s = submeshes[i+2];
            if (f < 0 || c <= 0 || s < 0 || s >= slotLimit ||
                f != std::floor(f) || c != std::floor(c) || s != std::floor(s))
                return invalid("submeshes", "invalid submesh triple");
            m.submeshes.push_back({std::uint32_t(f), std::uint32_t(c), std::uint32_t(s)});
            maxSlot = std::max(maxSlot, std::uint32_t(s));
        }
    }
    if (m.normals.empty()) {
        if (auto err = render::computeNormals(m)) return *err;
    }
    ModelAsset model;
    MeshAsset part;
    part.key = "mesh/body";
    part.name = "body";
    part.data = std::move(m);
    for (std::uint32_t s = 0; s <= maxSlot; ++s) {
        part.materials.push_back(s);
        model.materials.push_back({"material/slot" + std::to_string(s), "slot" + std::to_string(s), {}, {}});
    }
    model.meshes.push_back(std::move(part));
    model.nodes.push_back({"node/body", "body", -1, {}, {0}});
    if (auto err = normalize(model)) return *err;
    return Value{std::move(model)};
}

Result<Value> rawImage(const Request& r) {
    const double w = r.params.at("width"), h = r.params.at("height");
    if (w < 1 || w > 4096 || h < 1 || h > 4096 || w != std::floor(w) || h != std::floor(h))
        return invalid("size", "width and height must be integers in [1,4096]");
    const auto usageText = r.option("usage", "color");
    Usage usage = Usage::Color;
    if (usageText == "data") usage = Usage::Data;
    else if (usageText == "normal") usage = Usage::Normal;
    else if (usageText != "color") return invalid("usage", "expected color, data or normal");
    const auto pixels = r.array("pixels");
    const auto expected = std::size_t(w) * std::size_t(h) * 4;
    if (pixels.size() != expected)
        return invalid("pixels", "expected " + std::to_string(expected) + " RGBA channel values");
    ImageAsset image;
    image.usage = usage;
    image.sourceFormat = "rgba8";
    image.sourceChannels = 4;
    image.bitDepth = 8;
    image.texture.width = std::uint32_t(w);
    image.texture.height = std::uint32_t(h);
    image.texture.srgb = (usage == Usage::Color);
    image.texture.pixels.resize(expected);
    for (std::size_t i = 0; i < expected; ++i) {
        if (pixels[i] < 0 || pixels[i] > 255 || pixels[i] != std::floor(pixels[i]))
            return invalid("pixels[" + std::to_string(i) + "]", "expected integer in [0,255]");
        image.texture.pixels[i] = std::uint8_t(pixels[i]);
        if (i % 4 == 3 && image.texture.pixels[i] < 255) image.alpha = true;
    }
    return Value{std::move(image)};
}

Result<Value> rawProfile(const Request& r) {
    ContourSet out;
    out.rings.assign(r.rings.begin(), r.rings.end());
    out.closed = r.params.at("closed") != 0.0;
    if (auto err = validate(out)) return *err;
    return Value{std::move(out)};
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
        Operator op{1, {{"width",64},{"height",64},{"tile",8}}, 0, checker};
        op.outputKind = "image"; op.category = "texture";
        op.summary = "Procedural RGBA8 checkerboard texture seeded for phase.";
        op.example = "api.gen.checker{width=64, height=64, tile=8}";
        add("checker", std::move(op));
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
        op.summary = "Horizontal XZ cubic Bezier ribbon strip facing +Y.";
        op.example = "api.gen.ribbon{length=24, width=3, segments=32, control1=4}";
        add("ribbon", std::move(op));
    }
    {
        Operator op{1, {}, 2, merge};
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
    {
        Operator op{1, {}, 0, rawMesh};
        op.outputKind = "model"; op.category = "raw";
        op.arrayDefaults = {{"positions",{}},{"indices",{}},{"normals",{}},{"uvs",{}},{"colors",{}},{"tangents",{}},{"submeshes",{}}};
        op.summary = "Build a model directly from raw vertex/index arrays.";
        op.example = "api.gen.mesh{positions={0,0,0, 1,0,0, 0,1,0}, indices={0,1,2}}";
        add("mesh", std::move(op));
    }
    {
        Operator op{1, {{"width",1},{"height",1}}, 0, rawImage};
        op.outputKind = "image"; op.category = "raw";
        op.stringDefaults = {{"usage","color"}};
        op.paramMeta["usage"] = {"Image color space/usage", {}, {}, false, {"color","data","normal"}};
        op.arrayDefaults = {{"pixels",{}}};
        op.summary = "Build an RGBA8 image directly from raw channel values.";
        op.example = "api.gen.image{width=1, height=1, pixels={255,255,255,255}}";
        add("image", std::move(op));
    }
    {
        Operator op{1, {{"closed",1}}, 0, rawProfile, true};
        op.outputKind = "profile"; op.category = "profile";
        op.summary = "Create a reusable 2D ContourSet from rings.";
        op.example = "api.gen.profile{rings={{-1,-1,1,-1,1,1,-1,1}}}";
        add("profile", std::move(op));
    }
    return result;
}
}
