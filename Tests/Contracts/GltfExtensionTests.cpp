// Extensions of glTF: compressed meshes and pictures, lights, cameras, older materials and many texture coordinates.
#include "ModelSupport.hpp"
#include <iostream>

namespace {
using namespace modeltest;
fs::path folder;

std::string replaced(std::string text, const std::string& from, const std::string& to) {
    for (std::size_t at = 0; (at = text.find(from, at)) != text.npos; at += to.size()) text.replace(at, from.size(), to);
    return text;
}
const std::string square = raw<float>({0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}), corners = raw<float>({0, 0, 1, 0, 1, 1, 0, 1});
const std::string triangles = raw<std::uint16_t>({0, 1, 2, 0, 2, 3});
const std::string scene = R"("scenes":[{"nodes":[0]}])";
std::string data(const std::string& bytes) { return "data:application/octet-stream;base64," + base64(bytes); }

void draco() {
    const auto plain = good("a.glb", {{"a.glb", slurp(folder / "models/blender.glb")}}), packed = good("a.glb", {{"a.glb", slurp(folder / "models/blender-draco.glb")}});
    const auto a = shapeOf(plain.model), b = shapeOf(packed.model);
    check(near(float(a.area), float(b.area), .01f) && near(a.low, b.low, .001f) && near(a.high, b.high, .001f), "Draco holds the same shape: " + say(b.low) + " to " + say(b.high));
    const auto& from = plain.model.meshes.at(0).data, &to = packed.model.meshes.at(0).data;
    check(from.positions.size() == to.positions.size() && to.uvs.size() == to.positions.size(), "Draco holds every attribute");
    // The order of the vertices is its own, but each is one of the originals.
    for (std::size_t i = 0; i < to.positions.size(); ++i) {
        bool found = false;
        for (std::size_t k = 0; k < from.positions.size(); ++k)
            found |= near(to.positions[i], from.positions[k], .001f) && near(to.normals[i], from.normals[k], .01f) && near(to.uvs[i].x, from.uvs[k].x, .001f) && near(to.uvs[i].y, from.uvs[k].y, .001f);
        check(found, "a vertex of Draco is not in the original");
    }
    auto broken = slurp(folder / "models/blender-draco.glb");
    for (std::size_t i = broken.size() - 200; i < broken.size() - 150; ++i) broken[i] = char(i * 37);
    bad(import("a.glb", {{"a.glb", broken}}), ErrorCode::Corrupt, "meshes/0/primitives/0: glb: Draco", "damaged Draco data");
}

void meshopt() {
    const auto text = slurp(folder / "models/meshopt/MeshoptCubeTest.gltf"), bytes = slurp(folder / "models/meshopt/MeshoptCubeTest.bin"), spare = slurp(folder / "models/meshopt/MeshoptCubeTestFallback.bin");
    Files files{{"a.gltf", text}, {"MeshoptCubeTest.bin", bytes}, {"MeshoptCubeTestFallback.bin", spare}};
    const Options skip{{"missing", "skip"}};  // The pictures with the labels.
    const auto packed = good("a.gltf", files, skip);
    check(packed.model.meshes.size() > 20 && packed.lost("the picture is missing"), "every filter and mode of the test of Khronos");
    // The same file for a program that does not know the extension.
    files["a.gltf"] = replaced(text, "KHR_meshopt_compression", "XXX_meshopt_compression");
    const auto plain = good("a.gltf", files, skip);
    check(packed.model.meshes.size() == plain.model.meshes.size(), "as many meshes");
    for (std::size_t i = 0; i < plain.model.meshes.size(); ++i) {
        const auto& a = packed.model.meshes[i].data, &b = plain.model.meshes[i].data;
        check(a.indices.size() == b.indices.size() && a.positions.size() == b.positions.size() && a.colors.size() == b.colors.size(), packed.model.meshes[i].name + ": as much data");
        const std::size_t step = a.topology == render::Topology::Triangles ? 3 : 1;
        for (std::size_t k = 0; k + step <= a.indices.size(); k += step) {
            // Triangles may come in another order and begin at another corner.
            bool found = false;
            for (std::size_t j = 0; j < b.indices.size() && !found; ++j) {
                found = true;
                for (std::size_t corner = 0; corner < step; ++corner) {
                    const auto x = a.indices[k + corner], y = b.indices[j - j % step + (j + corner) % step];
                    found &= near(a.positions[x], b.positions[y], 1e-3f) && near(a.normals[x], b.normals[y], .02f) && (a.colors.empty() || near(a.colors[x].g, b.colors[y].g, .01f));
                }
            }
            check(found, packed.model.meshes[i].name + ": the same triangles, not one at " + say(a.positions[a.indices[k]]));
        }
    }
    // Without the copy for others, the file says so and names no file.
    files["a.gltf"] = replaced(text, R"("uri": "MeshoptCubeTestFallback.bin",)", "");
    if (files["a.gltf"] == text) files["a.gltf"] = replaced(text, R"("uri":"MeshoptCubeTestFallback.bin",)", "");
    check(files["a.gltf"] != text, "the test finds the copy");
    files.erase("MeshoptCubeTestFallback.bin");
    check(good("a.gltf", files, skip).model == packed.model, "the copy is not needed");
    files["MeshoptCubeTest.bin"].replace(200, bytes.size() - 200, std::string(bytes.size() - 200, '\x11'));
    bad(import("a.gltf", files, skip), ErrorCode::Corrupt, "/meshopt: gltf: the compressed data is damaged", "damaged data");
}

// A square whose material has the given JSON, with `views` more pieces of data.
std::string withMaterial(const std::string& material, const std::string& more, const std::string& attributes = R"("TEXCOORD_0":1)", const std::vector<std::string>& extra = {}) {
    Buffer b;
    b.add(square, 4, 5126, "VEC3"), b.add(corners, 4, 5126, "VEC2"), b.add(triangles, 6, 5123, "SCALAR");
    for (const auto& each : extra) b.add(each, 4, 5126, "VEC2");
    return b.embedded(R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,)" + attributes + R"(},"indices":2,"material":0}]}],"nodes":[{"mesh":0}],"materials":[)" + material + "]," + more + "," + scene);
}

void pictures() {
    const auto material = R"({"name":"m","pbrMetallicRoughness":{"baseColorTexture":{"index":0}}})";
    const auto from = [&](const std::string& extension, const std::string& file) {
        const auto json = withMaterial(material, R"("extensionsUsed":[")" + extension + R"("],"images":[{"uri":")" + data(slurp(folder / "ramps.png")) + R"("},{"uri":")" + file + R"("}],
            "textures":[{"source":0,"extensions":{")" + extension + R"(":{"source":1}}}])");
        const auto r = good("Art/a.gltf", {{"Art/a.gltf", json}, {"Art/" + file, slurp(folder / file)}});
        check(r.losses.empty(), extension + ": nothing is left out");
        return r.picture(r.material("m"), "baseColor").texture;
    };
    check(from("EXT_texture_webp", "ramps.webp").width == 48, "WebP in glTF");
    check(from("MSFT_texture_dds", "ramps-bc3.dds").format == render::PixelFormat::BC3, "DDS in glTF");
    const auto basis = from("KHR_texture_basisu", "r8g8b8a8_srgb_mip_blze.ktx2");
    check(render::traits(basis.format).compressed() && !basis.mipPixels.empty(), "KTX2 in glTF, still compressed and with its smaller levels");
}

void samplers() {
    const auto filter = [](const std::string& sampler) {
        const auto r = good("a.gltf", {{"a.gltf", withMaterial(R"({"name":"m","pbrMetallicRoughness":{"baseColorTexture":{"index":0}}})", R"("samplers":[)" + sampler + R"(],"images":[{"uri":")" +
                                                                   data(slurp(folder / "ramps.png")) + R"("}],"textures":[{"source":0,"sampler":0}])")}});
        return std::pair{r.model.images.at(0).texture.filter, r.lost("blocky far away")};
    };
    using render::Filter;
    check(filter(R"({"magFilter":9728,"minFilter":9987})") == std::pair{Filter::Crisp, false}, "blocks close up, smooth far away");
    check(filter(R"({"magFilter":9728,"minFilter":9984})") == std::pair{Filter::Nearest, false}, "blocks everywhere");
    check(filter(R"({"magFilter":9729,"minFilter":9987})") == std::pair{Filter::Linear, false} && filter("{}") == std::pair{Filter::Linear, false}, "smooth");
    check(filter(R"({"magFilter":9729,"minFilter":9728})") == std::pair{Filter::Linear, true}, "the other way round is said");
}

void lights() {
    const Files files{{"a.glb", slurp(folder / "models/blender.glb")}, {"a.fbx", slurp(folder / "models/blender.fbx")}};
    const auto none = good("a.glb", files);
    check(none.lost("3 light(s) left out") && none.lost("1 camera(s) left out") && !none.node("Lamp").object, "only when asked for");
    check(good("a.glb", files, {{"lights", "1"}}).lost("lightScale: 1 / 683"), "says what Blender does");
    const auto glb = good("a.glb", files, {{"lights", "1"}, {"cameras", "1"}, {"lightScale", std::to_string(1. / 683)}}), fbx = good("a.fbx", files, {{"lights", "1"}, {"cameras", "1"}});
    for (const char* name : {"Lamp", "Sun", "Spot"}) {
        const auto& a = *glb.node(name).object->light, &b = *fbx.node(name).object->light;
        check(a.kind == b.kind && near(a.intensity / b.intensity, 1, 1e-3f) && near(a.color, b.color) && near(a.outer, b.outer, 1e-3f) && near(a.range / b.range, 1, 1e-2f),
              std::string(name) + " is alike in GLB and FBX: " + std::to_string(a.intensity) + " and " + std::to_string(b.intensity) + ", " + say(a.color) + " and " + say(b.color) + ", " + say({a.range, a.outer, float(int(a.kind))}) + " and " + say({b.range, b.outer, float(int(b.kind))}));
        check(near(glb.node(name).local.axis[2], fbx.node(name).local.axis[2]) && near(glb.node(name).local.origin, fbx.node(name).local.origin), std::string(name) + ": the same place");
    }
    const auto &a = *glb.node("Eye").object->lens, &b = *fbx.node("Eye").object->lens;
    check(near(a.fovY, b.fovY, 1e-3f) && near(a.nearPlane, b.nearPlane) && near(a.farPlane, b.farPlane, 1e-2f), "the camera is alike");
    const auto hand = good("a.gltf", {{"a.gltf", R"({"asset":{"version":"2.0"},"extensionsUsed":["KHR_lights_punctual"],"extensions":{"KHR_lights_punctual":{"lights":[{"type":"point","intensity":314.15927,"range":3}]}},
        "cameras":[{"type":"orthographic","orthographic":{"xmag":4,"ymag":3,"znear":0,"zfar":9}},{"type":"perspective","perspective":{"yfov":1,"znear":0.5}}],
        "nodes":[{"name":"l","extensions":{"KHR_lights_punctual":{"light":0}}},{"name":"flat","camera":0},{"name":"far","camera":1}],"scenes":[{"nodes":[0,1,2]}]})"}}, {{"lights", "1"}, {"cameras", "1"}});
    const auto& lamp = *hand.node("l").object->light;
    check(lamp.natural && near(lamp.intensity, 100, 1e-3f) && lamp.range == 3, "candela, and the range of the file");
    check(hand.node("flat").object->lens->orthographic && hand.node("flat").object->lens->height == 6 && hand.node("far").object->lens->farPlane >= 1000, "cameras by hand");
}

void coordinates() {
    const std::string more = R"("images":[{"uri":")" + data(slurp(folder / "ramps.png")) + R"("}],"textures":[{"source":0}])";
    const std::vector<std::string> sets{raw<float>({2, 2, 2, 2, 2, 2, 2, 2}), raw<float>({3, 3, 3, 3, 3, 3, 3, 3})};
    const std::string attributes = R"("TEXCOORD_0":1,"TEXCOORD_1":1,"TEXCOORD_2":3,"TEXCOORD_3":4)";
    const auto r = good("a.gltf", {{"a.gltf", withMaterial(R"({"name":"m","pbrMetallicRoughness":{"baseColorTexture":{"index":0,"texCoord":3}},"emissiveTexture":{"index":0,"texCoord":2}})", more, attributes, sets)}});
    const auto& mesh = r.model.meshes.at(0).data;
    const auto& uv = r.material("m").data.uv;
    check(mesh.uvs.at(0).x == 2 && mesh.uvs1.at(0).x == 3 && uv.at(render::MaterialTexture::Base).set == 1 && !uv.contains(render::MaterialTexture::Emissive) && r.material("m").textures.size() == 2,
          "any two of many sets of texture coordinates");
    const auto three = good("a.gltf", {{"a.gltf", withMaterial(R"({"name":"m","pbrMetallicRoughness":{"baseColorTexture":{"index":0,"texCoord":0}},"normalTexture":{"index":0,"texCoord":2},"emissiveTexture":{"index":0,"texCoord":3}})",
                                                               more, attributes, sets)}});
    check(three.lost("TEXCOORD_3 is a third set") && three.material("m").textures.size() == 2, "a third set in one material is said");
}

void glossiness() {
    const auto material = [](const std::string& more) {
        return R"({"name":"m","extensions":{"KHR_materials_pbrSpecularGlossiness":{"diffuseFactor":[0.5,0.25,0.125,1],"specularFactor":[0.2,0.4,0.6],"glossinessFactor":0.75)" + more + "}}}";
    };
    const std::string used = R"("extensionsUsed":["KHR_materials_pbrSpecularGlossiness"])";
    const auto plain = good("a.gltf", {{"a.gltf", withMaterial(material(""), used)}}).material("m").data;
    check(plain.metallic == 0 && plain.roughness == .25f && plain.ior == 1000 && near(plain.specularColor, {.2f, .4f, .6f}) && plain.baseColor.g == .25f, "numbers");
    const auto r = good("a.gltf", {{"a.gltf", withMaterial(material(R"(,"specularGlossinessTexture":{"index":0})"), used + R"(,"images":[{"uri":")" + data(slurp(folder / "ramps.png")) + R"("}],"textures":[{"source":0}])")}});
    const auto& m = r.material("m");
    const auto from = texel(r.picture(m, "specularColor"), 2, 2);
    const auto to = texel(r.picture(m, "metallicRoughness"), 2, 2);
    check(m.data.roughness == 1 && r.picture(m, "specularColor").usage == content::Usage::Color && std::abs(to[1] - (255 - from[3] * .75f)) <= 1, "gloss in alpha becomes roughness in green: " + std::to_string(from[3]) + " " + std::to_string(to[1]));
    const auto mirror = good("a.gltf", {{"a.gltf", withMaterial(R"({"name":"m","extensions":{"KHR_materials_ior":{"ior":0}}})", R"("extensionsUsed":["KHR_materials_ior"])")}});
    check(mirror.material("m").data.ior == 1000, "an index of refraction of 0 is a mirror");
}

void layers() {
    const std::string used = R"("extensionsUsed":["KHR_materials_sheen","KHR_materials_anisotropy","KHR_materials_iridescence"],"images":[{"uri":")" + data(slurp(folder / "ramps.png")) + R"("}],"textures":[{"source":0}])";
    const auto r = good("a.gltf", {{"a.gltf", withMaterial(R"({"name":"m","extensions":{
        "KHR_materials_sheen":{"sheenColorFactor":[0.1,0.2,0.3],"sheenRoughnessFactor":0.4,"sheenColorTexture":{"index":0},"sheenRoughnessTexture":{"index":0}},
        "KHR_materials_anisotropy":{"anisotropyStrength":0.6,"anisotropyRotation":0.5,"anisotropyTexture":{"index":0}},
        "KHR_materials_iridescence":{"iridescenceFactor":0.7,"iridescenceIor":1.4,"iridescenceThicknessMinimum":200,"iridescenceTexture":{"index":0},"iridescenceThicknessTexture":{"index":0}}}})", used)}});
    const auto& m = r.material("m");
    check(r.losses.empty() && near(m.data.sheenColor, {.1f, .2f, .3f}) && m.data.sheenRoughness == .4f && m.data.anisotropy == .6f && m.data.anisotropyRotation == .5f && m.data.iridescence == .7f &&
              m.data.iridescenceIor == 1.4f && m.data.iridescenceThickness == render::Vec2{200, 400}, "every number");
    for (const char* role : {"sheenColor", "sheenRoughness", "anisotropy", "iridescence", "iridescenceThickness"})
        check(r.picture(m, role).usage == (std::string(role) == "sheenColor" ? content::Usage::Color : content::Usage::Data), role);
    const auto& tangents = r.model.meshes.at(0).data.tangents;
    check(tangents.size() == 4 && near(tangents[0].x, 1) && tangents[0].w == -1, "a mesh with stretched highlights gets its tangents");
    check(good("a.gltf", {{"a.gltf", withMaterial(R"({"name":"m"})", R"("extras":1)")}}).model.meshes.at(0).data.tangents.empty(), "others do without");
    const auto bare = good("a.gltf", {{"a.gltf", withMaterial(R"({"name":"m","extensions":{"KHR_materials_sheen":{"sheenColorFactor":[1,1,1]}}})", R"("extensionsUsed":["KHR_materials_sheen"])")}});
    check(bare.material("m").data.sheenRoughness == 0, "what the file leaves out is what glTF says, not what the engine says");
    const auto obj = good("a.obj", {{"a.obj", "mtllib a.mtl\nusemtl m\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nf 1/1 2/2 3/3\n"}, {"a.mtl", "newmtl m\nPs 0.5\naniso 0.25\nanisor 0.5\n"}});
    check(obj.material("m").data.sheenColor.x == .5f && obj.material("m").data.anisotropy == .25f && near(obj.material("m").data.anisotropyRotation, pi), "MTL");
}

void missing() {
    const Files files{{"a.gltf", withMaterial(R"({"name":"m","pbrMetallicRoughness":{"baseColorTexture":{"index":0},"baseColorFactor":[1,0,0,1]}})", R"("images":[{"uri":"gone.png"}],"textures":[{"source":0}])")}};
    bad(import("a.gltf", files), ErrorCode::MissingInput, "gone.png", "a missing picture");
    const auto r = good("a.gltf", files, {{"missing", "skip"}});
    check(r.material("m").textures.empty() && r.material("m").data.baseColor.g == 0 && r.lost("gone.png"), "left out when asked for");
}
}

int main(int, char** args) {
    folder = args[1];
    int failed = 0;
    const std::pair<const char*, void (*)()> tests[]{{"Draco", draco}, {"meshopt", meshopt}, {"pictures", pictures}, {"samplers", samplers}, {"lights and cameras", lights},
                                                     {"texture coordinates", coordinates}, {"specular and glossiness", glossiness}, {"sheen, anisotropy and thin film", layers}, {"missing pictures", missing}};
    for (const auto& [name, run] : tests) try {
        run();
    } catch (const std::exception& e) {
        std::cerr << name << ": " << e.what() << "\n";
        ++failed;
    }
    if (!failed) std::cout << "all glTF extensions passed\n";
    return failed;
}
