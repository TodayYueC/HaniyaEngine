#include <haniya/import/Import.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace fs = std::filesystem;
namespace c = haniya::content;
namespace r = haniya::render;
namespace a = haniya::assets;
namespace imp = haniya::importers;
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(#__VA_ARGS__ " failed at line " + std::to_string(__LINE__)); } while(false)

template<class T> T take(c::Result<T> result) {
    if (auto* e = std::get_if<c::Error>(&result)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(result));
}
void ok(c::Status s) { if (s) throw std::runtime_error(s->path + ": " + s->message); }

void samples(const fs::path& dir) {
    auto root = take(a::SourceRoot::open(dir));
    c::Collector out;
    ok(imp::importFile(root, "Art/pip.png", {}, out));
    const auto& image = out.images.at("Art/pip.png");
    CHECK(image.texture.width == 128 && image.texture.height == 36 && image.alpha && image.texture.srgb);
    ok(imp::importFile(root, "Sounds/spark.wav", {}, out));
    const auto& sound = out.sounds.at("Sounds/spark.wav");
    CHECK(sound.sampleRate == 48000 && sound.channels == 1 && sound.frames == 11520 && sound.seconds == .24);
    auto bad = sound;
    bad.seconds = std::numeric_limits<double>::quiet_NaN();
    CHECK(out.sound("bad", bad) && !out.sounds.contains("bad"));
    CHECK(out.sound("Art/pip.png",sound)->code == c::ErrorCode::Conflict);
    ok(imp::importFile(root, "Models/fox.glb", {}, out));
    const auto& model = out.models.at("Models/fox.glb");
    CHECK(!model.nodes.empty() && !model.meshes.empty() && model.facts.bounds.high.y > 1);
    CHECK(out.dependencies == std::vector<std::string>{"Art/pip.png","Models/fox.glb","Sounds/spark.wav"});
}

void hierarchy(const fs::path& dir) {
    fs::create_directories(dir);
    const float points[] = {0,0,0, 1,0,0, 0,1,0};
    std::ofstream(dir / "tri data.bin", std::ios::binary).write(reinterpret_cast<const char*>(points),sizeof points);
    std::ofstream(dir / "scene.gltf") << R"({
        "asset":{"version":"2.0"},
        "buffers":[{"byteLength":36,"uri":"tri%20data.bin"}],
        "bufferViews":[{"buffer":0,"byteLength":36}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],
        "meshes":[{"name":"tri","primitives":[{"attributes":{"POSITION":0}}]}],
        "nodes":[{"name":"leaf","mesh":0,"scale":[-1,1,1]},
                 {"name":"root","children":[0,2],"translation":[2,3,0]},
                 {"name":"other","mesh":0}],
        "scenes":[{"nodes":[1]}],"scene":0
    })";
    auto root = take(a::SourceRoot::open(dir));
    c::Collector imported;
    ok(imp::importFile(root, "scene.gltf", {2,"bottom"}, imported));
    const auto& model = imported.models.at("scene.gltf");
    CHECK(imported.dependencies == std::vector<std::string>{"scene.gltf","tri data.bin"});
    CHECK(model.nodes.size() == 3 && model.meshes.size() == 1 && model.nodes[1].mirrored);
    CHECK(model.nodes[1].parent == 0 && model.nodes[2].parent == 0 && !model.nodes[2].mirrored);
    CHECK(model.facts.offset == r::Vec3{-4,-6,0});
    CHECK(model.facts.bounds == r::Bounds{{-2,0,0},{2,2,0}});

    // Construct the same source procedurally. Compare every field, including winding,
    // topology, derived normals, material slots and parent-relative transforms.
    c::ModelAsset generated;
    c::MaterialAsset material;
    material.key = "defaultMaterial";
    material.data.metallic = 1;
    generated.materials.push_back(material);
    c::MeshAsset mesh;
    mesh.name = "tri";
    mesh.key = "mesh/tri";
    mesh.data.positions = {{0,0,0},{1,0,0},{0,1,0}};
    mesh.data.indices = {0,1,2};
    mesh.data.normals.assign(3, {0,0,1});
    mesh.materials = {0};
    generated.meshes.push_back(mesh);
    generated.nodes = {{"node/root","root",-1,{},{}},{"node/leaf","leaf",0,{},{0}},{"node/other","other",0,{},{0}}};
    generated.nodes[0].local.origin = {2,3,0};
    generated.nodes[1].local.axis[0].x = -1;
    ok(c::normalize(generated, 2, "bottom"));
    c::Collector procedural;
    ok(procedural.model("scene.gltf", generated));
    CHECK(procedural.models == imported.models);
    CHECK(c::digest(generated) == c::digest(model));
    generated.meshes[0].data.positions[0].x = .25f;
    CHECK(c::digest(generated) != c::digest(model));

    r::Resources resources;
    auto tx = resources.begin();
    const auto handles = take(c::upload(model,tx));
    CHECK(!resources.mesh(handles.meshes[0]));
    ok(tx.commit());
    CHECK(*resources.mesh(handles.meshes[0]) == mesh.data);
    generated.nodes[0].parent = 1;
    CHECK(procedural.model("bad",generated) && !procedural.models.contains("bad"));
    generated.nodes[0].parent = -1;
    generated.meshes[0].materials[0] = 7;
    CHECK(c::validate(generated)->code == c::ErrorCode::OutOfRange);
}

int main(int argc, char** argv) try {
    CHECK(argc == 3);
    samples(argv[1]);
    hierarchy(argv[2]);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
