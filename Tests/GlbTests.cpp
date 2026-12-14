#include "Engine/Glb.hpp"

#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using nlohmann::json;
using namespace haniya;
namespace fs = std::filesystem;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Fixture {
    fs::path file = fs::temp_directory_path() /
        ("haniya-glb-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".glb");
    json doc = json::parse(R"({
        "asset":{"version":"2.0"},
        "buffers":[{"byteLength":51}],
        "bufferViews":[{"buffer":0,"byteLength":48,"byteStride":16},
                       {"buffer":0,"byteOffset":48,"byteLength":3}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",
                      "min":[0,0,0],"max":[2,1,0]},
                     {"bufferView":1,"componentType":5121,"count":3,"type":"SCALAR"}],
        "materials":[{"pbrMetallicRoughness":{"baseColorFactor":[0.21404114,0.001,1,1]}}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],
        "nodes":[{"translation":[4,0,0],"children":[1]},
                 {"mesh":0,"scale":[-2,3,1]},
                 {"mesh":0,"matrix":[1,0,0,0,0,1,0,0,0,0,1,0,6,0,0,1]}],
        "scenes":[{"nodes":[2]},{"nodes":[0,2]}],"scene":1
    })");
    float positions[12]{0,0,0,99, 2,0,0,99, 0,1,0,99};
    unsigned char indices[4]{0,1,2,0};

    ~Fixture() {
        std::error_code ignored;
        fs::remove(file, ignored);
    }

    Geometry load() const {
        auto text = doc.dump();
        while (text.size() % 4) text += ' ';
        const auto size = static_cast<std::uint32_t>(text.size());
        const std::uint32_t header[]{0x46546c67, 2, 28 + size + 52, size, 0x4e4f534a};
        const std::uint32_t bin[]{52, 0x004e4942};
        std::ofstream out(file, std::ios::binary);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out.write(reinterpret_cast<const char*>(header), sizeof header);
        out << text;
        out.write(reinterpret_cast<const char*>(bin), sizeof bin);
        out.write(reinterpret_cast<const char*>(positions), sizeof positions);
        out.write(reinterpret_cast<const char*>(indices), sizeof indices);
        out.close();
        return loadGlb(file);
    }
};

void rejects(auto change, const char* reason) {
    Fixture f;
    change(f);
    try {
        f.load();
    } catch (const std::runtime_error& e) {
        if (std::string_view(e.what()).starts_with("GLB: ")) return;
        throw;
    }
    throw std::runtime_error(reason);
}

void testImport() {
    Fixture f;
    const auto g = f.load();
    check(g.vertices.size() == 6 && g.sourceSize == Vec3{8,3,0}, "hierarchy or scene bounds");
    check(g.vertices[0].position == Vec3{0,-.5f,0} && g.vertices[1].position == Vec3{0,.5f,0} &&
          g.vertices[2].position == Vec3{-.5f,-.5f,0} && g.vertices[4].position == Vec3{.5f,-.5f,0},
          "mirrored winding or matrix transform");
    for (const auto& v : g.vertices) {
        check(v.normal == Vec3{0,0,1}, "flat normal");
        check(std::abs(v.color[0] - .5f) < .00001f && std::abs(v.color[1] - .01292f) < .00001f &&
              std::abs(v.color[2] - 1) < .00001f, "linear to sRGB");
    }
    f.doc.erase("scene");
    auto& primitive = f.doc["meshes"][0]["primitives"][0];
    primitive.erase("indices");
    primitive.erase("material");
    f.positions[6] = 4;
    f.doc["accessors"][0]["max"][2] = 4;
    const auto plain = f.load();
    check(plain.vertices.size() == 3 && plain.sourceSize == Vec3{2,1,4} &&
          plain.vertices[0].color == Vec3{1,1,1}, "non-indexed first scene or default material");
    const auto n = plain.vertices[0].normal;
    check(std::abs(n[0] + .70710678f) < .00001f && n[1] == 0 &&
          std::abs(n[2] - .70710678f) < .00001f, "normal after axis scaling");
}

void testErrors() {
    rejects([](Fixture& f) { f.doc["buffers"][0]["uri"] = "other.bin"; }, "external file");
    rejects([](Fixture& f) { f.doc["images"] = {{{"uri","a.png"}}}; }, "texture image");
    rejects([](Fixture& f) { f.doc["animations"] = json::array({json::object()}); }, "animation");
    rejects([](Fixture& f) { f.doc["skins"] = {{{"joints",{1}}}}; }, "skin");
    rejects([](Fixture& f) { f.doc["meshes"][0]["primitives"][0]["mode"] = 5; }, "strip");
    rejects([](Fixture& f) { f.doc["bufferViews"][1]["byteOffset"] = 50; }, "view overrun");
    rejects([](Fixture& f) { f.doc["accessors"][0]["byteOffset"] = 8; }, "accessor overrun");
    rejects([](Fixture& f) { f.doc["accessors"][0]["count"] = 3000001; }, "count limit");
    rejects([](Fixture& f) { f.indices[2] = 3; }, "index overrun");
    rejects([](Fixture& f) { f.indices[2] = 0; }, "degenerate triangle");
    rejects([](Fixture& f) { f.positions[4] = std::numeric_limits<float>::infinity(); }, "infinity");
    rejects([](Fixture& f) { f.doc["nodes"][1]["scale"][0] = 0; }, "singular transform");
    rejects([](Fixture& f) { f.doc["buffers"][0]["byteLength"] = 53; }, "short BIN");
}
} // namespace

int main() {
    try {
        testImport();
        testErrors();
    } catch (const std::exception& e) {
        std::cerr << "GlbTests: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
