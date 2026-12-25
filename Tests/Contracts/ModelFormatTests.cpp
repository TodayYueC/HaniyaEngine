// glTF, GLB, OBJ and MTL: what the formats allow, what is refused, and what is reported as lost.
#include "ModelSupport.hpp"
#include <haniya/import/Import.hpp>
#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <stdexcept>

namespace {
using namespace haniya;
using assets::Kind;
using base::ErrorCode;
using content::ModelAsset;
using Files = std::map<std::string, std::string, std::less<>>;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
const assets::Importers table = importers::standard();

struct Loaded {
    std::optional<ModelAsset> model;
    base::Error error{};
    std::vector<content::Loss> losses;
    bool lost(std::string_view what) const {
        for (const auto& loss : losses)
            if (loss.what.find(what) != std::string::npos || loss.where.find(what) != std::string::npos) return true;
        return false;
    }
};
Loaded load(const std::string& path, std::string_view bytes, const Files& files, const importers::Settings& settings) {
    Loaded out;
    const auto file = [&](std::string_view name) -> base::Result<std::string_view> {
        const auto it = files.find(name);
        if (it == files.end()) return base::Error{ErrorCode::MissingInput, std::string(name), "file not found"};
        return std::string_view(it->second);
    };
    auto result = importers::load(table, {path, bytes, file, &table}, Kind::Model, settings, out.losses);
    if (auto* error = std::get_if<base::Error>(&result)) out.error = *error;
    else out.model = std::get<ModelAsset>(std::get<content::Value>(std::move(result)));
    return out;
}
Loaded load(const std::string& path, std::string_view bytes, const Files& files = {}, bool strict = false) {
    importers::Settings settings;
    settings.strict = strict;
    return load(path, bytes, files, settings);
}
ModelAsset good(const std::string& path, std::string_view bytes, const Files& files = {}, bool strict = true) {
    auto out = load(path, bytes, files, strict);
    check(out.model.has_value(), path + ": " + out.error.path + ": " + out.error.message);
    return std::move(*out.model);
}
void bad(const std::string& path, std::string_view bytes, ErrorCode code, const std::string& where, const Files& files = {}) {
    const auto out = load(path, bytes, files);
    check(!out.model, path + " should not load");
    check(out.error.code == code, path + ": unexpected " + std::string(base::codeName(out.error.code)) + ": " + out.error.message);
    check(out.error.path.find(where) != std::string::npos || out.error.message.find(where) != std::string::npos,
          path + ": " + where + " is not named in " + out.error.path + ": " + out.error.message);
}

using modeltest::base64, modeltest::Buffer, modeltest::glb, modeltest::raw;
const std::string square = raw<float>({0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0});
const std::string corners = raw<float>({0, 0, 1, 0, 1, 1, 0, 1});
const std::string triangles = raw<std::uint16_t>({0, 1, 2, 0, 2, 3});
// 2 x 1 pixels: red and green.
const std::string bmp("BM\x3e\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\2\0\0\0\1\0\0\0\1\0\x18\0\0\0\0\0\x08\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"
                      "\0\0\xff\0\xff\0\0\0", 62);
const std::string scene = R"("scenes":[{"nodes":[0]}])";

void materialsAndTextures() {
    Buffer b;
    b.add(square, 4, 5126, "VEC3");
    b.add(corners, 4, 5126, "VEC2");
    b.add(raw<std::uint8_t>({0, 0, 255, 0, 255, 255, 0, 255}), 4, 5121, "VEC2", R"(,"normalized":true)");
    b.add(triangles, 6, 5123, "SCALAR");
    b.add(raw<std::uint8_t>({255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 0}), 4, 5121, "VEC4", R"(,"normalized":true)");
    const std::string texture = R"({"index":0,"texCoord":1,"extensions":{"KHR_texture_transform":{"offset":[0.25,0.5],"scale":[2,3],"rotation":0.5}}})";
    const std::string rest = R"("samplers":[{"wrapS":33648,"wrapT":33071,"magFilter":9728,"minFilter":9728}],
        "images":[{"uri":"data:image/png;base64,)" + base64(bmp) + R"("}],"textures":[{"source":0,"sampler":0}],
        "extensionsUsed":["KHR_texture_transform","KHR_materials_clearcoat","KHR_materials_specular","KHR_materials_ior","KHR_materials_emissive_strength"],
        "extensionsRequired":["KHR_texture_transform"],
        "materials":[{"name":"all","pbrMetallicRoughness":{"baseColorTexture":)" + texture + R"(,"metallicRoughnessTexture":{"index":0},"roughnessFactor":0.4},
          "normalTexture":{"index":0,"scale":0.5},"occlusionTexture":{"index":0,"strength":0.25},"emissiveTexture":{"index":0},"emissiveFactor":[1,0.5,0],
          "alphaMode":"MASK","alphaCutoff":0.3,"doubleSided":true,
          "extensions":{"KHR_materials_emissive_strength":{"emissiveStrength":4},"KHR_materials_ior":{"ior":1.33},
            "KHR_materials_clearcoat":{"clearcoatFactor":0.8,"clearcoatRoughnessFactor":0.1,"clearcoatTexture":{"index":0},"clearcoatRoughnessTexture":{"index":0},"clearcoatNormalTexture":{"index":0,"scale":2}},
            "KHR_materials_specular":{"specularFactor":0.6,"specularColorFactor":[0.5,1,2],"specularTexture":{"index":0},"specularColorTexture":{"index":0}}}}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1,"TEXCOORD_1":2,"COLOR_0":4},"indices":3,"material":0}]}],
        "nodes":[{"mesh":0}],)" + scene;
    const auto m = good("all.gltf", b.embedded(rest));
    check(good("all.glb", glb(b.json(rest), b.bytes)) == m, "GLB and data URIs give the same model");
    const auto& mat = m.materials.at(0);
    std::map<std::string, content::TextureSlot> slots;
    for (const auto& slot : mat.textures) slots[slot.role] = slot;
    for (const char* role : {"baseColor", "metallicRoughness", "normal", "occlusion", "emissive", "clearcoat", "clearcoatRoughness", "clearcoatNormal", "specular", "specularColor"})
        check(slots.contains(role), std::string("no ") + role + " texture");
    const auto& uv = mat.data.uv.at(*content::materialTexture("baseColor"));
    check(uv.set == 1 && uv.offset == render::Vec2{.25f, .5f} && uv.scale == render::Vec2{2, 3} && uv.rotation == .5f, "UV set and transform");
    check(mat.data.ior == 1.33f && mat.data.clearcoat == .8f && mat.data.specular == .6f && mat.data.emissive.x == 4 && mat.data.occlusionStrength == .25f &&
          mat.data.normalScale == .5f && mat.data.cutoff == .3f && mat.data.doubleSided, "material values");
    const auto& image = m.images.at(slots["baseColor"].image).texture;
    check(image.width == 2 && image.wrap == render::Wrap::Mirror && image.wrapV == render::Wrap::Clamp && image.filter == render::Filter::Nearest,
          "a BMP named PNG with mirrored and clamped wrapping");
    check(m.meshes[0].data.uvs1.size() == 4 && m.meshes[0].data.uvs1[2] == render::Vec2{1, 1} && m.meshes[0].data.colors.size() == 4, "second UV set and colours");
}

// Two parts wear one material with pictures, and only the first has texture coordinates.
void partsWithoutCoordinates() {
    Buffer b;
    b.add(square, 4, 5126, "VEC3");
    b.add(raw<float>({0, 0, 1, 0, 1, 1, 0, 1}), 4, 5126, "VEC2");
    const std::string material = R"("images":[{"uri":"data:image/png;base64,)" + base64(bmp) + R"("}],"textures":[{"source":0}],"materials":[{"name":"bark","doubleSided":true,
        "pbrMetallicRoughness":{"baseColorFactor":[0.5,0.25,1,1],"baseColorTexture":{"index":0},"roughnessFactor":0.7},"normalTexture":{"index":0,"texCoord":1}}],)";
    const auto part = [](const std::string& more) { return R"({"attributes":{"POSITION":0)" + more + R"(},"mode":5,"material":0})"; };
    const auto tree = b.embedded(material + R"("meshes":[{"name":"tree","primitives":[)" + part(R"(,"TEXCOORD_0":1,"TEXCOORD_1":1)") + "," + part("") + "," + part(R"(,"TEXCOORD_0":1)") + "," +
                                 part("") + R"(]}],"nodes":[{"mesh":0}],)" + scene);
    const auto m = load("tree.gltf", tree);
    check(m.model.has_value(), m.error.path + ": " + m.error.message);
    const auto worn = [&](std::size_t i) -> const content::MaterialAsset& { return m.model->materials.at(m.model->meshes.at(i).materials.at(0)); };
    const auto &whole = worn(0), &bare = worn(1), &half = worn(2);
    check(whole.textures.size() == 2 && &whole == &m.model->materials[0], "the part with coordinates keeps the material");
    check(bare.textures.empty() && bare.data.uv.empty() && bare.data.baseColor == whole.data.baseColor && bare.data.roughness == .7f && bare.data.doubleSided, "a part without them keeps the rest");
    check(half.textures.size() == 1 && half.textures[0].role == "baseColor" && half.data.uv.empty(), "a part without the second set keeps the pictures of the first");
    check(&worn(3) == &bare && m.model->materials.size() == 3, "equal parts share a material");
    check(m.losses.size() == 2 && m.lost("the parts tree (mesh/tree/primitive/1), tree (mesh/tree/primitive/3) have no") && m.lost("bark (") && m.losses[0].what.ends_with("without its textures: baseColor, normal") && m.lost("second set") && m.losses[1].what.ends_with(": normal"),
          "each part is told with its material and pictures");
    check(!load("tree.gltf", tree, {}, true).model, "strict refuses it");
    // The same in a format that has no rule about it.
    const Files files{{"a.mtl", "newmtl paint\nKd 0.5 0.5 0.5\nmap_Kd p.bmp\n"}, {"p.bmp", bmp}};
    const auto plain = load("a.obj", "mtllib a.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl paint\nf 1 2 3\n", files);
    check(plain.model && plain.lost("has no texture coordinates") && plain.model->materials.at(plain.model->meshes.at(0).materials.at(0)).textures.empty(), "OBJ without vt");
}

void primitivesAndInstances() {
    Buffer b;
    b.add(square, 4, 5126, "VEC3");
    // Two of four vertices are replaced by a sparse accessor without a base.
    b.add(raw<std::uint8_t>({1, 3}), 2, 5121, "SCALAR");
    b.add(raw<float>({5, 0, 0, 0, 6, 0}), 2, 5126, "VEC3");
    b.accessors += R"(,{"count":4,"componentType":5126,"type":"VEC3","sparse":{"count":2,"indices":{"bufferView":1,"componentType":5121},"values":{"bufferView":2}}})";
    ++b.count;
    b.views += R"(,{"buffer":0,"byteLength":4})";  // Keeps view and accessor numbers equal.
    b.add(raw<float>({0, 0, 0, 10, 0, 0, 0, 0, 10}), 3, 5126, "VEC3");
    b.add(raw<float>({1, 1, 1, 2, 2, 2, 1, 1, 1}), 3, 5126, "VEC3");
    const auto primitive = [](int mode, int position = 0) { return R"({"attributes":{"POSITION":)" + std::to_string(position) + R"(},"mode":)" + std::to_string(mode) + "}"; };
    std::string list;
    for (int mode = 0; mode < 7; ++mode) list += primitive(mode, mode == 4 ? 4 : 0) + ",";  // Triangles come in threes.
    const auto m = good("modes.gltf", b.embedded(R"("extensionsUsed":["EXT_mesh_gpu_instancing"],
        "meshes":[{"name":"modes","primitives":[)" + list + primitive(0, 3) + R"(]},{"name":"stone","primitives":[)" + primitive(5) + R"(]}],
        "nodes":[{"mesh":0,"children":[1]},{"name":"field","mesh":1,"scale":[-1,1,1],"extensions":{"EXT_mesh_gpu_instancing":{"attributes":{"TRANSLATION":4,"SCALE":5}}}}],)" + scene));
    using render::Topology;
    const std::pair<Topology, std::size_t> expected[]{{Topology::Points, 4}, {Topology::Lines, 4}, {Topology::Lines, 8}, {Topology::Lines, 6},
                                                      {Topology::Triangles, 3}, {Topology::Triangles, 6}, {Topology::Triangles, 6}};
    for (std::size_t i = 0; i < 7; ++i)
        check(m.meshes.at(i).data.topology == expected[i].first && m.meshes[i].data.indices.size() == expected[i].second, "primitive mode " + std::to_string(i));
    check(m.meshes[7].data.positions[1] == base::Vec3{5, 0, 0} && m.meshes[7].data.positions[2] == base::Vec3{}, "sparse accessor");
    std::size_t stones = 0, mirrored = 0;
    for (const auto& node : m.nodes)
        for (const auto mesh : node.meshes)
            if (m.meshes[mesh].name.starts_with("stone")) ++stones, mirrored += node.mirrored;
    check(stones == 3 && mirrored == 3, "three mirrored instances, got " + std::to_string(stones));
    check(m.facts.bounds.low.x == -12 && m.facts.bounds.high.z == 10, "bounds include every instance");
}

void lossesAndErrors() {
    Buffer b;
    b.add(square, 4, 5126, "VEC3");
    b.add(raw<std::uint8_t>({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}), 4, 5121, "VEC4");
    b.add(raw<float>({1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}), 4, 5126, "VEC4");
    b.add(raw<float>({0}), 1, 5126, "SCALAR", R"(,"min":[0],"max":[0])");
    b.add(raw<float>({0, 0, 0}), 1, 5126, "VEC3");
    const auto skinned = b.embedded(R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2},"targets":[{"POSITION":0}],"mode":5}]}],
        "nodes":[{"mesh":0,"skin":0},{"name":"bone"}],"skins":[{"joints":[1]}],
        "animations":[{"channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}],"samplers":[{"input":3,"output":4}]}],"cameras":[{"type":"perspective","perspective":{"yfov":1,"znear":0.1}}],"scenes":[{"nodes":[0,1]}])");
    const auto still = load("hero.gltf", skinned);
    std::string said;
    for (const auto& loss : still.losses) said += loss.where + ": " + loss.what + "; ";
    check(still.model && still.lost("animation") && still.lost("skin") && still.lost("morph") && still.lost("camera"), "skins, animations, morph targets and cameras are reported: " + said + still.error.path + " " + still.error.message);
    check(load("hero.gltf", skinned, {}, true).error.code == ErrorCode::Unsupported, "strict refuses them");

    const std::string plain = R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"mode":5}]}],"nodes":[{"mesh":0}],)" + scene;
    const auto whole = glb(b.json(plain), b.bytes);
    bad("cut.glb", std::string_view(whole).substr(0, whole.size() - 40), ErrorCode::Corrupt, "cut.glb");
    bad("cut.gltf", std::string_view(b.embedded(plain)).substr(0, 200), ErrorCode::Corrupt, "cut.gltf");
    bad("model.obj", whole, ErrorCode::InvalidValue, "the content is glb");
    bad("model.glb", b.embedded(plain), ErrorCode::InvalidValue, "the content is gltf");
    check(good("model", whole) == good("model.glb", whole), "a GLB without an extension");
    // The picture of a model is held to the same rule.
    bad("skin.gltf", b.embedded(R"("images":[{"uri":"skin.png"}],"textures":[{"source":0}],"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0},"mode":5,"material":0}]}],"nodes":[{"mesh":0}],)" + scene), ErrorCode::InvalidValue, "the content is bmp", {{"skin.png", bmp}});
    bad("far.gltf", b.json(plain, "gone.bin"), ErrorCode::MissingInput, "gone.bin");
    bad("short.gltf", b.json(plain, "short.bin"), ErrorCode::Corrupt, "buffers/0", {{"short.bin", "abc"}});
    bad("unknown.gltf", b.embedded(R"("extensionsRequired":["EXT_of_tomorrow"],"extensionsUsed":["EXT_of_tomorrow"],)" + plain), ErrorCode::Unsupported, "EXT_of_tomorrow");
    Buffer wrong;
    wrong.add(square, 4, 5126, "VEC3");
    wrong.add(raw<std::uint16_t>({0, 1, 9}), 3, 5123, "SCALAR");
    bad("index.gltf", wrong.embedded(R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"nodes":[{"mesh":0}],)" + scene),
        ErrorCode::OutOfRange, "meshes/0");
}

void wavefront() {
    const Files files{{"Models/house.mtl", "newmtl brick\nKd 0.5 0.25 1\nmap_Kd -clamp on Art/wall.bmp\nPr 0.3\nPm 1\nd 0.5\nnewmtl line\nKd 1 0 0\n"},
                      {"Models/Art/wall.bmp", bmp}};
    const std::string obj = "# a concave wall with a line and a point\nmtllib house.mtl\no wall\nv 0 0 0\nv 4 0 0\nv 4 4 0\nv 2 1 0\nv 0 4 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt .5 .2\nvt 0 1\n"
                            "usemtl brick\nf 1/1 2/2 3/3 4/4 5/5\nusemtl line\nl 1 2 \\\n 3\np -1\n";
    const auto m = good("Models/house.obj", obj, files);
    check(m.meshes.size() == 3, "one mesh per topology and material");
    std::map<render::Topology, const content::MeshAsset*> by;
    for (const auto& mesh : m.meshes) by[mesh.data.topology] = &mesh;
    const auto& wall = *by.at(render::Topology::Triangles);
    float area = 0;
    for (std::size_t i = 0; i < wall.data.indices.size(); i += 3) {
        const auto& p = wall.data.positions;
        const auto a = p[wall.data.indices[i]], c = p[wall.data.indices[i + 1]], d = p[wall.data.indices[i + 2]];
        const float z = cross(c - a, d - a).z / 2;
        check(z > 0, "triangles keep the polygon's side");
        area += z;
    }
    check(std::abs(area - 10) < 1e-4f, "a concave polygon covers exactly its area, got " + std::to_string(area));
    const auto& brick = m.materials.at(wall.materials[0]);
    check(std::abs(brick.data.baseColor.r - .214f) < .001f && brick.data.baseColor.a == .5f && brick.data.roughness == .3f && brick.data.metallic == 1 &&
          brick.data.alpha == render::AlphaMode::Blend && brick.textures.size() == 1,
          "MTL values: " + std::to_string(brick.data.baseColor.r) + " " + std::to_string(brick.data.baseColor.a) + " " + std::to_string(brick.data.roughness) + " " +
          std::to_string(brick.data.metallic) + " " + std::to_string(brick.textures.size()) + " " + brick.name);
    check(m.images.at(0).texture.wrap == render::Wrap::Clamp, "-clamp");
    check(m.materials.at(by.at(render::Topology::Lines)->materials[0]).name == "line" && by.at(render::Topology::Lines)->data.indices.size() == 4, "lines keep their material");
    check(by.at(render::Topology::Points)->data.positions.at(0) == base::Vec3{0, 4, 0}, "negative indices count from the end");
    bad("Models/house.glb", obj, ErrorCode::InvalidValue, "the content is obj", files);
    bad("a.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 4\n", ErrorCode::OutOfRange, "line 4");
    bad("a.obj", "v 0 0 zero\n", ErrorCode::Corrupt, "line 1");
    bad("a.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2", ErrorCode::Corrupt, "line 4");
    bad("a.obj", "mtllib gone.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", ErrorCode::MissingInput, "gone.mtl");
    // Points, texture coordinates and normals count towards the budget before any face uses them.
    for (const std::string row : {"v 1 2 3\n", "v 1 2 3 .1 .2 .3\n", "vt 1 2\n", "vn 1 2 3\n"}) {
        std::string many;
        for (int i = 0; i < 1000; ++i) many += row;
        importers::Settings tight;
        tight.limit.bytes = 4000;
        const auto out = load("a.obj", many + "v 0 0 0\nf 1 1 1\n", {}, tight);
        check(!out.model && out.error.code == ErrorCode::OutOfRange && out.error.path.starts_with("a.obj#line ") && out.error.message.find("limits.resourceMemoryMiB") != std::string::npos,
              row + "over the budget: " + out.error.path + ": " + out.error.message);
        tight.limit.bytes = 40'000;
        check(load("a.obj", many + "v 0 0 0\nv 1 0 0\nv 0 1 0\nf -1 -2 -3\n", {}, tight).model.has_value(), row + "within the budget");
    }
}

// Beyond what used to be refused: 256 MiB of input, 4,000,000 vertices in a primitive, 65,536 nodes.
void large() {
    constexpr std::size_t count = 22'500'000;
    std::string bin(count * 12, '\0');
    const float last[3]{1, 2, 3};
    std::memcpy(&bin[(count - 1) * 12], last, 12);
    std::string nodes, roots;
    for (int i = 0; i < 70'000; ++i) {
        nodes += i ? ",{}" : R"({"mesh":0})";
        roots += (i ? "," : "") + std::to_string(i);
    }
    const std::string json = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":)" + std::to_string(bin.size()) + R"(}],"bufferViews":[{"buffer":0,"byteLength":)" +
        std::to_string(bin.size()) + R"(}],"accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3","count":)" + std::to_string(count) +
        R"(}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"mode":0}]}],"nodes":[)" + nodes + R"(],"scenes":[{"nodes":[)" + roots + "]}]}";
    const auto bytes = glb(json, std::move(bin));
    check(bytes.size() > (std::size_t(256) << 20), "the file is larger than the old limit");
    const auto m = good("scan.glb", bytes);
    check(m.nodes.size() == 70'000 && m.meshes[0].data.positions.size() == count && m.facts.bounds.high == base::Vec3{1, 2, 3}, "large model");
}
}

int main() {
    int failed = 0;
    const std::pair<const char*, void (*)()> tests[]{{"materials and textures", materialsAndTextures}, {"parts without texture coordinates", partsWithoutCoordinates}, {"primitives and instances", primitivesAndInstances},
                                                     {"losses and errors", lossesAndErrors}, {"wavefront", wavefront}, {"large", large}};
    for (const auto& [name, run] : tests) try {
        run();
    } catch (const std::exception& e) {
        std::cerr << name << ": " << e.what() << "\n";
        ++failed;
    }
    if (!failed) std::cout << "ModelFormatTests: all passed\n";
    return failed;
}
