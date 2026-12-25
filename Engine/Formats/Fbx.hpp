#pragma once
#include "ModelParts.hpp"
#include <ufbx.h>
#include <memory>

namespace haniya::formats::fbx {
struct SceneFree {
    void operator()(ufbx_scene* scene) const { ufbx_free_scene(scene); }
};
using Scene = std::unique_ptr<ufbx_scene, SceneFree>;

inline std::string_view text(const ufbx_string& s) { return {s.data, s.length}; }
inline base::Vec3 vec(const ufbx_vec3& v) { return {float(v.x), float(v.y), float(v.z)}; }

// Where a file texture is: as the file spells it, relative to the model if it does so.
std::string fileOf(const ufbx_texture&);

class Looks {
public:
    Looks(const Source&, const Settings&, std::vector<Loss>&, ModelAsset&);
    // The look of a material, made when something wears it. Nothing is plain white.
    const Materials::Draft* of(const ufbx_material*);
    Materials worn;

private:
    void surface(const ufbx_material&, Materials::Draft&);
    std::optional<Map> map(const ufbx_material&, const ufbx_material_map&, const char* what);

    const Source& source_;
    std::vector<Loss>& losses_;
    Surface maps_;
    std::map<const ufbx_material*, std::unique_ptr<Materials::Draft>> drafts_;
};

// Appends what a mesh draws to `model` and returns the indices of its parts.
std::vector<std::uint32_t> addMesh(ModelAsset& model, const ufbx_mesh&, const ufbx_material_list& worn, const std::string& key, Looks&, const Settings&, double& used, std::vector<Loss>&);
// What moves the scene: places of the nodes of the file in the model, and the parts of its meshes.
struct Places {
    std::vector<std::int32_t> nodes;                                                  // By typed id, or -1.
    std::vector<std::pair<const ufbx_mesh*, std::vector<std::uint32_t>>> meshes;      // Each with its parts in the model.
};
// Weights and shapes of the vertices of a mesh, which are those `from` of the file. Joints are clusters of the skin until readRig.
void addBends(const ufbx_mesh&, const std::vector<std::uint32_t>& from, const std::string& key, render::MeshData&, std::vector<Loss>&);
void readRig(ModelAsset&, const ufbx_scene&, const Places&, const Settings&, std::vector<Loss>&);
[[noreturn]] void failed(const ufbx_error&);
std::vector<std::uint32_t> addCurve(ModelAsset& model, const ufbx_line_curve&, const ufbx_material_list& worn, const std::string& key, Looks&);
}
