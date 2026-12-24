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
std::vector<std::uint32_t> addCurve(ModelAsset& model, const ufbx_line_curve&, const ufbx_material_list& worn, const std::string& key, Looks&);
}
