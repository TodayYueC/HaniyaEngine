#include "RenderAssets.hpp"
#include "Engine/AssetPath.hpp"
#include "Engine/Model.hpp"
#include "Engine/Rotation.hpp"
#include "raymath.h"
#include "rlgl.h"
#include <algorithm>
#include <limits>
#include <map>

namespace haniya {
namespace {
namespace fs = std::filesystem;

constexpr auto vertexShader = R"(#version 330
in vec3 vertexPosition;
in vec3 vertexNormal;
in vec4 vertexColor;
uniform mat4 mvp;
uniform mat4 matNormal;
out vec3 normal;
out vec3 albedo;
void main() {
    gl_Position = mvp * vec4(vertexPosition, 1.0);
    normal = mat3(matNormal) * vertexNormal;
    albedo = vertexColor.rgb;
})";

constexpr auto litShader = R"(#version 330
in vec3 normal;
in vec3 albedo;
uniform vec4 colDiffuse;
out vec4 finalColor;
void main() {
    vec3 n = normalize(normal);
    float key = max(dot(n, normalize(vec3(-0.48, 0.84, 0.25))), 0.0);
    vec3 sky = mix(vec3(0.40, 0.34, 0.37), vec3(0.65, 0.74, 0.88), n.y * 0.5 + 0.5);
    vec3 light = sky + vec3(0.57, 0.50, 0.37) * key;
    finalColor = vec4(albedo * colDiffuse.rgb * light, 1.0);
})";

constexpr auto idShader = R"(#version 330
uniform vec4 colDiffuse;
out vec4 finalColor;
void main() { finalColor = colDiffuse; }
)";

Matrix transform(const Entity& e) {
    if (e.rotation == Vec3{})
        return MatrixMultiply(MatrixScale(e.size[0],e.size[1],e.size[2]),
                              MatrixTranslate(e.position[0],e.position[1],e.position[2]));
    // raylib stores matrix rows in declaration order. Scale the local axes
    // before rotation; DrawMesh derives the inverse-transpose normal matrix.
    const auto [x,y,z] = rotation(e.rotation).axes;
    return {x[0]*e.size[0], y[0]*e.size[1], z[0]*e.size[2], e.position[0],
            x[1]*e.size[0], y[1]*e.size[1], z[1]*e.size[2], e.position[1],
            x[2]*e.size[0], y[2]*e.size[1], z[2]*e.size[2], e.position[2],
            0, 0, 0, 1};
}

void upload(Mesh& mesh, const Geometry& source, Textures::Usage usage) {
    const auto count = source.vertices.size();
    if (!count || count > std::numeric_limits<unsigned>::max() / 12u)
        throw std::runtime_error("invalid GLB vertex count");
    mesh.vertexCount = int(count);
    mesh.triangleCount = mesh.vertexCount / 3;
    const auto bytes = unsigned(count) * 12u;
    mesh.vertices = static_cast<float*>(MemAlloc(bytes));
    mesh.normals = static_cast<float*>(MemAlloc(bytes));
    mesh.colors = static_cast<unsigned char*>(MemAlloc(unsigned(count)*4u));
    if (!mesh.vertices || !mesh.normals || !mesh.colors) throw std::bad_alloc();
    for (std::size_t i = 0; i < count; ++i) {
        const auto& v = source.vertices[i];
        for (int a = 0; a < 3; ++a) {
            mesh.vertices[3*i+a] = v.position[a];
            mesh.normals[3*i+a] = v.normal[a];
            mesh.colors[4*i+a] = static_cast<unsigned char>(std::clamp(v.color[a],0.f,1.f)*255.f+.5f);
        }
        mesh.colors[4*i+3] = 255;
    }
    UploadMesh(&mesh, false);
    if (!mesh.vboId || !mesh.vboId[0]) throw std::runtime_error("GLB buffer upload failed");
    // Only the interactive editor needs a CPU copy for geometric picking.
    if (usage != Textures::Usage::Editor) {
        MemFree(mesh.vertices);
        mesh.vertices = nullptr;
    }
    MemFree(mesh.normals);
    MemFree(mesh.colors);
    mesh.normals = nullptr;
    mesh.colors = nullptr;
}
}

nlohmann::json inspectModels(const Scene& scene, const fs::path& sceneFile) {
    auto models = nlohmann::json::array();
    const auto root = fs::canonical(fs::absolute(sceneFile).parent_path());
    std::map<std::string, std::vector<std::string>> references;
    for (const auto& e : scene.entities)
        if (!e.model.empty()) references[e.model].push_back(e.id);
    for (const auto& [path, ids] : references) {
        const auto geometry = loadGeometry(resolveAsset(root,path));
        auto buffers = nlohmann::json::array();
        for (const auto& uri : geometry.dependencies) {
            const auto prefix = path.substr(0,path.find_last_of('/')+1);
            buffers.push_back(prefix+uri);
        }
        models.push_back({{"path",path}, {"entities",ids}, {"sourceSize",geometry.sourceSize},
                          {"triangles",geometry.vertices.size()/3},{"buffers",std::move(buffers)}});
    }
    return models;
}

RenderAssets::RenderAssets(const Scene& scene, const fs::path& sceneFile, Usage usage)
    : sprites(scene,sceneFile,usage) {
    const auto root = fs::canonical(fs::absolute(sceneFile).parent_path());
    for (const auto& e : scene.entities) {
        if (e.model.empty()) continue;
        auto [it, inserted] = models_.try_emplace(e.model);
        if (inserted) upload(it->second.mesh, loadGeometry(resolveAsset(root,e.model)), usage);
    }
    if (models_.empty()) return;
    auto& material = surface_.material;
    material = LoadMaterialDefault();
    material.shader = LoadShaderFromMemory(vertexShader, usage == Usage::IdMask ? idShader : litShader);
    if (!IsShaderValid(material.shader) || material.shader.id == rlGetShaderIdDefault())
        throw std::runtime_error("GLB shader compilation failed");
}

int RenderAssets::drawModel(const Entity& e, Color tint) const {
    const auto& material = surface_.material;
    material.maps[MATERIAL_MAP_DIFFUSE].color = tint;
    const auto& mesh = models_.at(e.model).mesh;
    DrawMesh(mesh, material, transform(e));
    return mesh.triangleCount;
}

double RenderAssets::hitDepth(const Entity& e, Ray ray) const {
    const auto hit = GetRayCollisionMesh(ray, models_.at(e.model).mesh, transform(e));
    return hit.hit ? hit.distance : std::numeric_limits<double>::infinity();
}
}
