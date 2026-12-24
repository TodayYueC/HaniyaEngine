// FBX and COLLADA: files that other programs wrote, compared with what those programs show, and every way of writing
// geometry, transforms and materials that the formats have.
#include "FormatSupport.hpp"
#include <cmath>
#include <iostream>
#include <numbers>

namespace {
using namespace formattest;
using base::Vec3;
using content::ModelAsset;
using Files = std::map<std::string, std::string>;
constexpr float pi = std::numbers::pi_v<float>;
fs::path folder;

bool near(float a, float b, float within = 1e-4f) { return std::abs(a - b) <= within; }
bool near(Vec3 a, Vec3 b, float within = 1e-4f) { return near(a.x, b.x, within) && near(a.y, b.y, within) && near(a.z, b.z, within); }
std::string say(Vec3 v) { return std::to_string(v.x) + " " + std::to_string(v.y) + " " + std::to_string(v.z); }

struct Read {
    ModelAsset model;
    std::vector<content::Loss> losses;
    const content::NodeAsset& node(const std::string& name) const {
        for (const auto& n : model.nodes) if (n.name == name) return n;
        throw std::runtime_error("no node " + name);
    }
    const content::MaterialAsset& material(const std::string& name) const {
        for (const auto& m : model.materials) if (m.name == name) return m;
        throw std::runtime_error("no material " + name);
    }
    const ImageAsset& picture(const content::MaterialAsset& m, const std::string& role) const {
        for (const auto& t : m.textures) if (t.role == role) return model.images.at(t.image);
        throw std::runtime_error(m.name + " has no " + role);
    }
    bool lost(const std::string& what) const {
        for (const auto& l : losses) if ((l.where + ": " + l.what).find(what) != std::string::npos) return true;
        return false;
    }
};
Loaded import(const std::string& path, const Files& files, const Options& options = {}) { return load(files, path, options, "asset.model"); }
Read good(const std::string& path, const Files& files, const Options& options = {}) {
    auto loaded = import(path, files, options);
    check(bool(loaded.value), path + ": " + loaded.error.path + ": " + loaded.error.message);
    return {std::get<ModelAsset>(*loaded.value), loaded.losses};
}
Read file(const std::string& name, const Options& options = {}) { return good("Art/" + name, {{"Art/" + name, slurp(folder / name)}}, options); }

// What a model looks like whichever way it is cut into triangles and nodes.
struct Shape {
    double area = 0;
    Vec3 centre{}, low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
};
Shape shapeOf(const ModelAsset& m) {
    Shape out;
    std::vector<base::Affine> world;
    for (const auto& n : m.nodes) {
        world.push_back(n.parent < 0 ? n.local : world[std::size_t(n.parent)] * n.local);
        for (const auto i : n.meshes) {
            const auto& d = m.meshes[i].data;
            for (std::size_t k = 0; d.topology == render::Topology::Triangles && k < d.indices.size(); k += 3) {
                Vec3 p[3];
                for (std::size_t j = 0; j < 3; ++j) p[j] = world.back().point(d.positions[d.indices[k + j]]);
                const auto across = base::cross(p[1] - p[0], p[2] - p[0]);
                const float area = base::length(across) / 2;
                out.area += area;
                for (const auto& q : p) {
                    out.centre = out.centre + q * (area / 3);
                    out.low = {std::min(out.low.x, q.x), std::min(out.low.y, q.y), std::min(out.low.z, q.z)};
                    out.high = {std::max(out.high.x, q.x), std::max(out.high.y, q.y), std::max(out.high.z, q.z)};
                }
                const auto& a = d.positions;
                const auto local = base::cross(a[d.indices[k + 1]] - a[d.indices[k]], a[d.indices[k + 2]] - a[d.indices[k]]);
                check(base::dot(local, d.normals[d.indices[k]]) >= 0, "a triangle faces the way its normals point");
            }
        }
    }
    out.centre = out.centre * float(1 / out.area);
    return out;
}
std::array<int, 4> texel(const ImageAsset& image, std::uint32_t x, std::uint32_t y) {
    const auto* p = &image.texture.pixels.at((std::size_t(y) * image.texture.width + x) * 4);
    return {p[0], p[1], p[2], p[3]};
}

void fromMax() {
    // 3ds Max: inches, +Z up, and geometry that lies away from the pivot of its object. The OBJ is the same scene.
    const auto fbx = file("max_geometry_transform_7700_ascii.fbx");
    const auto obj = file("max_geometry_transform.obj", {{"scale", "0.0254"}});
    const auto a = shapeOf(fbx.model), b = shapeOf(obj.model);
    const auto turned = [](Vec3 v) { return Vec3{v.x, v.z, -v.y}; };
    check(near(float(a.area), float(b.area), 1e-3f) && near(a.centre, turned(b.centre)), "FBX shows what the OBJ shows: " + say(a.centre) + " and " + say(turned(b.centre)));
    check(near(a.low, {b.low.x, b.low.z, -b.high.y}) && near(a.high, {b.high.x, b.high.z, -b.low.y}), "bounds");
    check(fbx.model.facts.units == "inch" && fbx.model.facts.up == "+Z" && fbx.model.nodes.at(1).parent == 0, "facts and hierarchy");

    // A physical material whose pictures are inside the file.
    const auto inside = file("max_physical_material_textures_7500_binary.fbx");
    const auto& m = inside.material("PhysicalMaterial");
    check(m.data.metallic == 1 && m.data.roughness == 1 && m.data.clearcoat == 1 && near(m.data.ior, 1.52f), "pictures take the place of values");
    check(texel(inside.picture(m, "baseColor"), 2, 2) == std::array{124, 81, 81, 64}, "colour, with the opacity of another picture");
    check(texel(inside.picture(m, "metallicRoughness"), 2, 2)[1] == 50 && texel(inside.picture(m, "metallicRoughness"), 2, 2)[2] == 44, "roughness in green, metalness in blue");
    check(inside.lost("displacement") && inside.lost("base weight"), "says what is left out");
}

Files external() {
    Files files{{"Art/model.fbx", slurp(folder / "max_pbr_metal_rough_material_7700_ascii.fbx")}};
    for (const char* name : {"diffuse", "transparency", "roughness", "metallic", "emissive", "ambient", "normal"})
        files["Art/textures/checkerboard_" + std::string(name) + ".png"] = slurp(folder / "textures" / ("checkerboard_" + std::string(name) + ".png"));
    return files;
}
void picturesBeside() {
    auto files = external();
    const auto all = good("Art/model.fbx", files);
    const auto& m = all.material("01 - Default");
    check(texel(all.picture(m, "baseColor"), 2, 2) == std::array{124, 81, 81, 64} && all.picture(m, "emissive").usage == content::Usage::Color, "pictures beside the model");
    check(all.picture(m, "normal").usage == content::Usage::Normal && all.picture(m, "occlusion").usage == content::Usage::Data, "how pictures are read");

    // The same pictures directly beside the model.
    Files flat{{"Art/model.fbx", files["Art/model.fbx"]}};
    for (const auto& [name, bytes] : files)
        if (name.ends_with(".png")) flat["Art/" + name.substr(name.rfind('/') + 1)] = bytes;
    check(good("Art/model.fbx", flat).model == all.model, "pictures are found beside the model too");

    files.erase("Art/textures/checkerboard_roughness.png");
    bad(import("Art/model.fbx", files), ErrorCode::MissingInput, "textures\\checkerboard_roughness.png: not found as Art/textures/checkerboard_roughness.png, Art/checkerboard_roughness.png", "a missing picture");
    const auto without = good("Art/model.fbx", files, {{"missing", "skip"}});
    const auto& n = without.material("01 - Default");
    check(near(n.data.roughness, .06f) && n.data.metallic == 1 && without.lost("checkerboard_roughness.png: the picture is missing"), "without a picture the value counts");
    files["Art/textures/checkerboard_roughness.png"] = "no picture";
    bad(import("Art/model.fbx", files, {{"missing", "skip"}}), ErrorCode::Corrupt, "checkerboard_roughness.png", "a broken picture is an error even so");
}

void fromBlender() {
    const auto plain = file("blender.fbx");
    check(plain.lost("3 light(s) left out; { lights: true }") && plain.lost("1 camera(s) left out") && !plain.node("Lamp").object, "lights and cameras only when asked for");
    const auto r = file("blender.fbx", {{"lights", "1"}, {"cameras", "1"}});
    const auto& base = r.node("Base");
    const auto& top = r.node("Top");
    check(near(base.local.origin, {1, 3, -2}) && near(base.local.axis[0], {1, 0, 0}), "meters and +Y up without a scale on the nodes: " + say(base.local.origin));
    check(top.parent == 0 && near(top.local.origin, {0, 0, 2}) && near(top.local.axis[0], {0, .5f, 0}) && top.meshes == base.meshes, "a child that shows the same mesh");
    const auto shape = shapeOf(r.model);
    check(near(shape.low, {0, 2, -3}) && near(shape.high, {2, 6, -1}), "where it is: " + say(shape.low) + " to " + say(shape.high));
    const auto& m = r.material("Metal").data;
    check(near(m.baseColor.r, .2f) && near(m.baseColor.a, .5f) && near(m.metallic, .75f) && near(m.roughness, .25f) && m.alpha == render::AlphaMode::Blend, "principled material");
    const auto& lamp = r.node("Lamp").object->light.value();
    // 400 pi watts in all directions are 100 one meter away; a quarter of the way to its end the light is as strong as in nature.
    const float distance = lamp.range / 4, there = lamp.intensity * 9 / 16;
    check(lamp.kind == render::LightKind::Point && near(there, 100 / (distance * distance), 1e-3f) && near(lamp.color, {1, .5f, .25f}), "lamp");
    const auto& sun = r.node("Sun");
    check(sun.object->light->kind == render::LightKind::Directional && near(sun.object->light->intensity, 2) && near(sun.local.axis[2], {0, 1, 0}), "the sun shines down");
    const auto& spot = r.node("Spot");
    check(near(spot.object->light->outer, pi / 6) && near(spot.local.axis[2], {0, 0, 1}), "spot light");
    const auto& eye = r.node("Eye");
    check(near(eye.object->lens->fovY, 2 * std::atan(std::tan(.5f) * 9 / 16), 1e-3f) && near(eye.object->lens->nearPlane, .25f) && near(eye.object->lens->farPlane, 50, 1e-2f) &&
          near(eye.local.origin, {0, 1, 10}) && near(eye.local.axis[2], {0, 0, 1}), "camera");
}

void collada() {
    const auto cube = file("cube_with_2UVs.DAE");
    const auto& mesh = cube.model.meshes.at(0).data;
    check(mesh.uvs.size() == mesh.positions.size() && mesh.uvs1.size() == mesh.positions.size() && mesh.indices.size() == 36 && cube.model.facts.units == "inch", "3ds Max: two sets of texture coordinates");
    shapeOf(cube.model);
    const auto lights = file("lights.dae", {{"lights", "1"}});
    check(lights.model.nodes.size() == 5 && near(lights.node("Lamp").local.origin, {0, 1, -1}) && near(lights.node("Spot").object->light->outer, pi / 8) && lights.lost("everywhere"), "Blender: lights");
    const auto cameras = file("cameras.dae", {{"cameras", "1"}});
    check(near(cameras.node("Camera").object->lens->fovY, .50338f) && cameras.node("Camera_002").object->lens->orthographic && near(cameras.node("Camera_003").object->lens->farPlane, 50), "Blender: cameras");
    const auto concave = shapeOf(file("ConcavePolygon.dae").model);
    check(concave.area > 0, "Lightwave: concave polygons");
    const auto skinned = file("box_nested_animation.dae");
    check(skinned.lost("skinning left out") && skinned.lost("animation left out") && !skinned.model.meshes.empty(), "Blender: a skin in its rest pose");
}

// Written by hand: `mesh` goes into <mesh>, `effect` into the common profile, `nodes` into the scene.
std::string dae(const std::string& mesh, const std::string& nodes, const std::string& effect = "<technique sid=\"c\"><lambert/></technique>",
                const std::string& unit = "1", const std::string& up = "Y_UP") {
    return "<?xml version=\"1.0\"?>\n<!-- by hand -->\n<COLLADA version=\"1.4.1\"><asset><unit meter=\"" + unit + "\"/><up_axis>" + up + "</up_axis></asset>\n"
           "<library_images><image id=\"pic\"><init_from>file:///C:/work/two%20by%20two.bmp</init_from></image></library_images>\n"
           "<library_effects><effect id=\"fx\"><profile_COMMON>" + effect + "</profile_COMMON></effect></library_effects>\n"
           "<library_materials><material id=\"look\" name=\"Look\"><instance_effect url=\"#fx\"/></material></library_materials>\n"
           "<library_geometries><geometry id=\"g\"><mesh>\n"
           "<source id=\"p\"><float_array id=\"pa\" count=\"18\">0 0 0  4 0 0  4 4 0  2 1 0  0 4 0  0 0 1</float_array><technique_common><accessor source=\"#pa\" count=\"6\" stride=\"3\">"
           "<param name=\"X\"/><param name=\"Y\"/><param name=\"Z\"/></accessor></technique_common></source>\n"
           "<source id=\"t\"><float_array id=\"ta\" count=\"4\">0 0 1 .25</float_array><technique_common><accessor source=\"#ta\" count=\"2\" stride=\"2\"><param name=\"S\"/><param name=\"T\"/></accessor></technique_common></source>\n"
           "<vertices id=\"v\"><input semantic=\"POSITION\" source=\"#p\"/></vertices>\n" + mesh + "\n</mesh></geometry></library_geometries>\n"
           "<library_nodes><node id=\"kept\"><translate>0 0 5</translate><instance_geometry url=\"#g\"/></node></library_nodes>\n"
           "<library_visual_scenes><visual_scene id=\"s\">" + nodes + "</visual_scene></library_visual_scenes><scene><instance_visual_scene url=\"#s\"/></scene></COLLADA>";
}
const std::string vertex = "<input semantic=\"VERTEX\" source=\"#v\" offset=\"0\"/>";
const std::string shown = "<node id=\"n\"><instance_geometry url=\"#g\"><bind_material><technique_common><instance_material symbol=\"s\" target=\"#look\">"
                          "<bind_vertex_input semantic=\"UV\" input_semantic=\"TEXCOORD\" input_set=\"3\"/></instance_material></technique_common></bind_material></instance_geometry></node>";

void colladaGeometry() {
    const auto area = [](const std::string& mesh) { return shapeOf(good("a.dae", {{"a.dae", dae(mesh, shown)}}).model).area; };
    check(near(float(area("<polylist count=\"2\">" + vertex + "<vcount>5 3</vcount><p>0 1 2 3 4 0 1 5</p></polylist>")), 12), "a concave polygon and a triangle");
    check(near(float(area("<polygons count=\"1\">" + vertex + "<p>0 1 2 3 4</p></polygons>")), 10), "polygons");
    check(near(float(area("<triangles count=\"2\">" + vertex + "<p>0 1 2 0 1 5</p></triangles>")), 10), "triangles");
    check(near(float(area("<tristrips count=\"1\">" + vertex + "<p>0 1 4 2</p></tristrips>")), 16), "strips");
    check(near(float(area("<trifans count=\"1\">" + vertex + "<p>0 1 2 4</p></trifans>")), 16), "fans");
    const auto lines = good("a.dae", {{"a.dae", dae("<linestrips count=\"1\">" + vertex + "<p>0 1 2</p></linestrips><triangles>" + vertex + "<p>0 1 2</p></triangles>", shown)}});
    check(lines.model.meshes.size() == 2 && lines.model.meshes[1].data.topology == render::Topology::Lines && lines.model.meshes[1].data.indices.size() == 4 &&
          lines.model.meshes[1].key == lines.model.meshes[0].key + "/lines", "lines beside triangles");

    const std::string triangle = "<triangles material=\"s\">" + vertex + "<input semantic=\"TEXCOORD\" source=\"#t\" offset=\"1\" set=\"3\"/><p>0 0 1 1 2 1</p></triangles>";
    const auto placed = good("a.dae", {{"a.dae", dae(triangle, "<node id=\"a\"><translate>1 0 0</translate><rotate>0 0 2 90</rotate><scale>2 1 1</scale><node id=\"b\"><matrix>1 0 0 3 0 1 0 0 0 0 1 0 0 0 0 1</matrix>"
                                                               "<instance_node url=\"#kept\"/></node></node><node id=\"eye\"><lookat>0 0 9 0 0 0 0 1 0</lookat></node><node id=\"slanted\"><skew>45 0 1 0 1 0 0</skew></node>", "<technique sid=\"c\"/>", "0.5", "Z_UP")}});
    // Half meters with +Z up: (x y z) is at (x z -y) / 2.
    check(near(placed.node("a").local.origin, {.5f, 0, 0}) && near(placed.node("a").local.axis[0], {0, 0, -2}) && near(placed.node("b").local.origin, {1.5f, 0, 0}) &&
          near(placed.node("kept").local.origin, {0, 0, 2.5f}) && placed.node("kept").parent == 1, "transforms in their order, units and axes");
    check(near(placed.node("eye").local.origin, {0, 4.5f, 0}) && near(placed.node("eye").local.axis[2], {0, 1, 0}) && near(placed.node("slanted").local.axis[0], {1, 0, -1}), "lookat and skew");
    const auto& uvs = placed.model.meshes.at(0).data.uvs;
    check(uvs.at(0) == render::Vec2{0, 1} && uvs.at(1) == render::Vec2{1, .75f}, "texture coordinates count from the top");
    check(good("a.dae", {{"a.dae", dae(triangle, shown, "<technique sid=\"c\"/>", "0,01")}}).model.facts.units == "centimeter", "a comma in a number");

    const auto wrong = [](const std::string& mesh, const std::string& nodes, ErrorCode code, const std::string& says) { bad(import("a.dae", {{"a.dae", dae(mesh, nodes)}}), code, says, says); };
    wrong("<triangles>" + vertex + "<p>0 1 6</p></triangles>", shown, ErrorCode::OutOfRange, "line 11: dae: names element 6 of 6");
    wrong("<triangles>" + vertex + "<p>0 1 x</p></triangles>", shown, ErrorCode::Corrupt, "line 11: dae: expected numbers in p, got 'x'");
    wrong("<triangles>" + vertex + "<p>0 1 -1</p></triangles>", shown, ErrorCode::Corrupt, "got '-1'");
    wrong("<polylist>" + vertex + "<vcount>4</vcount><p>0 1 2</p></polylist>", shown, ErrorCode::Corrupt, "vcount names more corners");
    wrong("<triangles><input semantic=\"VERTEX\" source=\"#gone\" offset=\"0\"/><p>0 1 2</p></triangles>", shown, ErrorCode::Corrupt, "'gone' does not exist");
    wrong("", "<node id=\"me\"><instance_node url=\"#me\"/></node>", ErrorCode::Corrupt, "shows itself");
    wrong("", "<node><instance_geometry url=\"other.dae#g\"/></node>", ErrorCode::Unsupported, "another file");
    wrong("", "<node><matrix>1 2 3</matrix></node>", ErrorCode::Corrupt, "matrix needs 16 numbers");
    const auto whole = dae("<triangles>" + vertex + "<p>0 1 2</p></triangles>", shown);
    for (const std::size_t at : {whole.size() / 4, whole.size() / 2, whole.size() - 5}) check(!import("a.dae", {{"a.dae", whole.substr(0, at)}}).value, "a file cut at " + std::to_string(at));
    bad(import("a.fbx", {{"a.fbx", whole}}), ErrorCode::InvalidValue, "the content is dae", "a wrong extension");
}

// A picture of two by two: red, green / blue, white, stored from the bottom as BMP does.
std::string bmp(std::array<std::array<unsigned char, 3>, 4> p) {
    std::string out = "BM";
    const auto n = [&](std::uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) out += char(v >> (8 * i)); };
    n(70, 4), n(0, 4), n(54, 4), n(40, 4), n(2, 4), n(2, 4), n(1, 2), n(24, 2), n(0, 4), n(16, 4), n(0, 4), n(0, 4), n(0, 4), n(0, 4);
    for (const int i : {2, 3, 0, 1}) {
        for (const int c : {2, 1, 0}) out += char(p[std::size_t(i)][std::size_t(c)]);
        if (i % 2) out += std::string(2, '\0');
    }
    return out;
}

void colladaMaterials() {
    const std::string triangle = "<triangles material=\"s\">" + vertex + "<input semantic=\"TEXCOORD\" source=\"#t\" offset=\"1\" set=\"3\"/><p>0 0 1 1 2 1</p></triangles>";
    const std::string sampled = "<newparam sid=\"surface\"><surface type=\"2D\"><init_from>pic</init_from></surface></newparam>"
                                "<newparam sid=\"sampler\"><sampler2D><source>surface</source><wrap_s>CLAMP</wrap_s><wrap_t>MIRROR</wrap_t></sampler2D></newparam>";
    const auto picture = bmp({{{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}}});
    const auto look = [&](const std::string& effect, const std::string& image) {
        const auto r = good("Models/a.dae", {{"Models/a.dae", dae(triangle, shown, effect)}, {"Models/two by two.bmp", image}});
        return std::pair{r, r.material("Look")};
    };
    {
        const auto [r, m] = look(sampled + "<technique sid=\"c\"><phong><emission><color>0 .5 0 1</color></emission><diffuse><texture texture=\"sampler\" texcoord=\"UV\"/></diffuse>"
                                 "<specular><color>.5 .5 .5 1</color></specular><shininess><float>6</float></shininess><transparent opaque=\"RGB_ZERO\"><color>.25 .25 .25 1</color></transparent>"
                                 "<transparency><float>1</float></transparency><index_of_refraction><float>1.3</float></index_of_refraction></phong></technique><extra><technique profile=\"MAX3D\"><double_sided>1</double_sided></technique></extra>", picture);
        const auto& image = r.picture(m, "baseColor");
        check(texel(image, 0, 0) == std::array{255, 0, 0, 255} && image.texture.wrap == render::Wrap::Clamp && image.texture.wrapV == render::Wrap::Mirror, "a picture through its sampler, by a path of another computer");
        check(near(m.data.emissive.y, .2140f) && near(m.data.roughness, .5f) && m.data.specular == 1 && near(m.data.ior, 1.3f) && m.data.doubleSided, "phong");
        check(near(m.data.baseColor.a, 1 - .0508f, 1e-3f) && m.data.alpha == render::AlphaMode::Blend, "transparency by colour");
    }
    {
        const auto [r, m] = look("<technique sid=\"c\"><constant><emission><color>1 0 0 1</color></emission></constant></technique>", picture);
        check(m.data.unlit && m.data.baseColor == render::Color{1, 0, 0, 1}, "constant shading");
    }
    const std::string bump = "<technique sid=\"c\"><lambert><diffuse><texture texture=\"pic\" texcoord=\"UV\"/></diffuse></lambert><extra><technique profile=\"FCOLLADA\"><bump><texture texture=\"pic\" texcoord=\"UV\"/></bump></technique></extra></technique>";
    {
        const auto [r, m] = look(bump, bmp({{{0, 0, 0}, {200, 200, 200}, {0, 0, 0}, {200, 200, 200}}}));
        const auto n = texel(r.picture(m, "normal"), 0, 0);
        check(r.picture(m, "normal").usage == content::Usage::Normal && n[1] == 128 && n[2] > 250, "heights become a normal map");
        const auto [other, ready] = look(bump, picture);
        check(texel(other.picture(ready, "normal"), 1, 0) == std::array{0, 255, 0, 255}, "and a normal map stays one");
    }
    const Files without{{"Models/a.dae", dae(triangle, shown, bump)}};
    bad(import("Models/a.dae", without), ErrorCode::MissingInput, "two by two.bmp: not found as Models/two by two.bmp, Models/textures/two by two.bmp", "a missing picture");
    check(good("Models/a.dae", without, {{"missing", "skip"}}).material("Look").textures.empty(), "left out when asked for");
    const std::string gone = "<node><instance_geometry url=\"#g\"><bind_material><technique_common><instance_material symbol=\"s\" target=\"#gone\"/></technique_common></bind_material></instance_geometry></node>";
    check(good("a.dae", {{"a.dae", dae(triangle, gone)}}).lost("'#gone' is not in the file"), "a material that is not there");
}

void broken() {
    const auto whole = slurp(folder / "blender.fbx"), text = slurp(folder / "max_geometry_transform_7700_ascii.fbx");
    int refused = 0;
    for (const auto* bytes : {&whole, &text})
        for (std::size_t part = 1; part < 16; ++part) {
            const auto cut = import("a.fbx", {{"a.fbx", bytes->substr(0, bytes->size() * part / 16)}});
            refused += !cut.value;
        }
    check(refused >= 24, "files that are cut short are refused: " + std::to_string(refused) + " of 30");
    for (std::size_t seed = 1; seed < 200; ++seed) {  // Whatever the bytes are, there is an answer.
        auto bytes = whole;
        for (std::size_t i = 0; i < 8; ++i) bytes[(seed * 7919 + i * 104729 * seed) % (bytes.size() - 64) + 64] = char(seed * 31 + i * 17);
        (void)import("a.fbx", {{"a.fbx", bytes}});
    }
    bad(import("a.fbx", {{"a.fbx", "Kaydara FBX Binary  \0"}}), ErrorCode::Corrupt, "a.fbx", "nothing but a name");
    bad(import("a.dae", {{"a.dae", whole}}), ErrorCode::InvalidValue, "the content is fbx", "a wrong extension");
    bad(import("a.fbx", {{"a.fbx", whole}}, {{"strict", "1"}}), ErrorCode::Unsupported, "(strict)", "strict");
}

// Heights of OBJ materials, and several channels put into one picture.
void wavefront() {
    const std::string obj = "mtllib a.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nusemtl m\nf 1/1 2/1 3/1\n";
    const auto heights = bmp({{{0, 0, 0}, {255, 255, 255}, {0, 0, 0}, {255, 255, 255}}});
    const auto r = good("a.obj", {{"a.obj", obj}, {"a.mtl", "newmtl m\nbump -bm 200 -clamp on h.bmp\nmap_Pr h.bmp\nmap_Pm h.bmp\n"}, {"h.bmp", heights}});
    const auto& m = r.material("m");
    // White is 200 / 200 of the width above black and one texel to the right, so the slope is one half towards the left.
    const float x = -1 / std::sqrt(2.f), expected = (x * .5f + .5f) * 255;
    const auto n = texel(r.picture(m, "normal"), 0, 0);
    check(std::abs(float(n[0]) - expected) <= 1 && n[1] == 128 && std::abs(float(n[2]) - (.5f - x * .5f) * 255) <= 1, "bump: " + std::to_string(n[0]) + " " + std::to_string(n[1]) + " " + std::to_string(n[2]));
    check(texel(r.picture(m, "metallicRoughness"), 1, 0) == std::array{255, 255, 255, 255} && r.losses.empty(), "one picture for roughness and metalness");
    bad(import("a.obj", {{"a.obj", obj}, {"a.mtl", "newmtl m\nmap_Pm C:\\m.bmp\n"}}), ErrorCode::MissingInput, "is not a path inside the project", "a path of another computer");
    const auto skipped = good("a.obj", {{"a.obj", obj}, {"a.mtl", "newmtl m\nmap_Pm C:\\m.bmp\n"}}, {{"missing", "skip"}});
    check(skipped.material("m").data.metallic == 0, "left out as if it had none");
}
}

int main(int, char** args) {
    folder = fs::path(args[1]) / "models";
    int failed = 0;
    const std::pair<const char*, void (*)()> tests[]{{"3ds Max", fromMax}, {"pictures beside", picturesBeside}, {"Blender", fromBlender}, {"COLLADA", collada}, {"COLLADA geometry", colladaGeometry},
                                                     {"COLLADA materials", colladaMaterials}, {"broken", broken}, {"OBJ materials", wavefront}};
    for (const auto& [name, run] : tests) try {
        run();
    } catch (const std::exception& e) {
        std::cerr << name << ": " << e.what() << "\n";
        ++failed;
    }
    if (!failed) std::cout << "all model files passed\n";
    return failed;
}
