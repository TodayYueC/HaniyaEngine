#include "ModelImport.hpp"
#include "Engine/AssetPath.hpp"
#include "Engine/Model.hpp"
#include <cmath>
#include <map>
#include <tuple>

namespace haniya {
namespace {
float linear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
}

render::Result<render::ModelData> importModel(const std::filesystem::path& root, std::string_view relative) {
    using render::Error;
    using render::ErrorCode;
    try {
        const auto file = resolveAsset(std::filesystem::weakly_canonical(root), std::string(relative));
        const auto geometry = loadGeometry(file);
        render::ModelData model;
        auto& mesh = model.mesh;
        // Legacy importers return a unit box; restore source units per axis.
        std::map<std::tuple<float, float, float, float, float, float, float, float, float>, std::uint32_t> unique;
        for (const auto& v : geometry.vertices) {
            const base::Vec3 p{v.position[0] * geometry.sourceSize[0], v.position[1] * geometry.sourceSize[1],
                               v.position[2] * geometry.sourceSize[2]};
            const base::Vec3 n{v.normal[0], v.normal[1], v.normal[2]};
            const render::Color c{linear(v.color[0]), linear(v.color[1]), linear(v.color[2]), 1};
            const auto key = std::tuple{p.x, p.y, p.z, n.x, n.y, n.z, c.r, c.g, c.b};
            auto [it, inserted] = unique.emplace(key, std::uint32_t(mesh.positions.size()));
            if (inserted) {
                mesh.positions.push_back(p);
                mesh.normals.push_back(n);
                mesh.colors.push_back(c);
            }
            mesh.indices.push_back(it->second);
        }
        model.materials.push_back({});
        model.dependencies = geometry.dependencies;
        if (auto error = render::validate(mesh)) {
            error->path = std::string(relative) + ": " + error->path;
            return *error;
        }
        return model;
    } catch (const std::exception& error) {
        return Error{ErrorCode::InvalidValue, std::string(relative), error.what()};
    }
}
}
