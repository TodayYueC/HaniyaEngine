#pragma once
#include "GltfMesh.hpp"
#include <array>

namespace haniya::importers {
// The materials of a glTF file with their pictures, written into a model in the order of the file.
class GltfMaterials {
public:
    // `ours`: the file is as the engine wrote it, so what stands in its extras holds.
    GltfMaterials(GltfData& data, const Source& source, const Settings& settings, std::vector<Loss>& losses, ModelAsset& model, bool ours, Spend spend)
        : data(data), source_(source), settings_(settings), losses_(losses), model_(model), ours_(ours), spend_(std::move(spend)) {}
    void read();
    // Which sets of texture coordinates become the first and the second for what wears material `index`.
    std::array<int, 2> sets(std::size_t index) const { return sets_.at(index); }

private:
    void one(const cgltf_material&, MaterialAsset&);
    void glossy(const cgltf_pbr_specular_glossiness&, MaterialAsset&);
    void texture(MaterialAsset&, const cgltf_texture_view&, std::string role, Usage, std::string channels);
    void bind(MaterialAsset&, const cgltf_texture_view&, std::uint32_t image, std::string role, std::string channels);
    void chooseSets(MaterialAsset&);
    bool gone(const cgltf_texture&, const std::string& where);
    std::uint32_t image(const cgltf_texture&, Usage, const std::string& where);
    ImageAsset load(const cgltf_texture&, Usage, const std::string& where);
    const cgltf_image& picture(const cgltf_texture&, const std::string& where) const;

    GltfData& data;
    const Source& source_;
    const Settings& settings_;
    std::vector<Loss>& losses_;
    ModelAsset& model_;
    const bool ours_;
    Spend spend_;
    std::map<std::pair<const cgltf_texture*, Usage>, std::uint32_t> images_;
    std::vector<std::array<int, 2>> sets_;
};
}
