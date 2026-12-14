#include "../Engine/Obj.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace haniya;
namespace fs = std::filesystem;

int main() try {
    const auto path = fs::temp_directory_path() /
        ("haniya-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".obj");
    struct Cleanup {
        fs::path file;
        ~Cleanup() { std::error_code ec; fs::remove(file, ec); }
    } cleanup{path};
    auto load = [&](const std::string& text) {
        std::ofstream output(path, std::ios::binary);
        output.exceptions(std::ios::failbit | std::ios::badbit);
        output << text;
        output.close();
        return loadObj(path);
    };
    auto reject = [&](const std::string& text) {
        try { load(text); }
        catch (const std::runtime_error&) { return; }
        throw std::runtime_error("accepted invalid OBJ: " + text.substr(0,100));
    };
    const std::string tri = "v +0 0 1\r\nv 4 0 1\nv 0 2 1\n";
    auto mesh = load(tri + "vn 0 0 -1\nvt .5 .5\nf -3/-1/-1 -2/1/1 -1/1/1 # comment");
    if (mesh.sourceSize != Vec3{4,2,0} || mesh.vertices.size() != 3 ||
        mesh.vertices[0].position != Vec3{-.5f,-.5f,0}) throw std::runtime_error("bounds");
    for (auto v : mesh.vertices)
        if (v.normal != Vec3{0,0,1} || v.color != Vec3{1,1,1}) throw std::runtime_error("shading");
    const std::string polygon = "v 0 0 0\nv 4 0 0\nv 4 0 4\nv 2 0 1\nv 0 0 4\n";
    for (int winding : {-1,1}) {
        mesh = load(polygon + (winding == -1 ? "f 1 2 3 4 5" : "f 5 4 3 2 1"));
        if (mesh.vertices.size() != 9) throw std::runtime_error("triangle count");
        float area = 0;
        for (size_t i = 0; i < 9; i += 3) {
            auto a = mesh.vertices[i].position, b = mesh.vertices[i+1].position, c = mesh.vertices[i+2].position;
            area += (b[2]-a[2])*(c[0]-a[0]) - (b[0]-a[0])*(c[2]-a[2]);
            if (mesh.vertices[i].normal[1] != float(winding)) throw std::runtime_error("winding");
        }
        if (area != 1.25f*winding) throw std::runtime_error("polygon area");
    }
    for (auto bad : {"", "f 1 2", "f 0 2 3", "f -4 2 3", "f 1 2 4", "f 1 1 2", "f 1/ 2 3",
                     "f 1//1 2//1 3//1", "f 1 2 3x", "v nan 0 0\nf 1 2 3", "f 1 2 3\nmtllib x",
                     "f 1 2 3\nusemtl x", "f 1 2 3\ncall x", "v 1 1 3\nf 1 2 4 3"})
        reject(tri + bad);
    reject(polygon + "f 1 3 2 5 4");
    reject(tri + "f 1 2 3\n#" + std::string(65536,'x'));
    std::cout << "OBJ tests passed\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
