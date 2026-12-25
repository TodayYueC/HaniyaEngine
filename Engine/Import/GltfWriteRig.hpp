#pragma once
#include "Extras.hpp"

namespace haniya::importers {
// Skeletons, weights, shapes and animations for writeGlb.
class RigWriter {
public:
    // Adds an accessor of `count` elements to the document.
    using Accessor = std::function<std::size_t(const void* data, std::size_t bytes, int component, std::size_t count, const char* type)>;
    RigWriter(const ModelAsset& model, Json& doc, Accessor accessor) : model_(model), doc_(doc), accessor_(std::move(accessor)) {}

    // Where a node that is a joint stands: animations only move what has a rotation, a scale and a position.
    void place(Json& node, std::int32_t joint) const;
    // Nodes for the joints that no node of the model is. `nodes` holds those of the model.
    void joints(std::vector<Json>& nodes, Json& roots);
    // What makes one glTF mesh of the parts `list` bend, for each of their primitives in turn, and the skin of its node.
    void bend(const std::vector<std::uint32_t>& list, Json& mesh, const std::vector<std::size_t>& partOf);
    std::optional<std::size_t> skinOf(const std::vector<std::uint32_t>& list);
    void animations();
    // The node `at` shows the parts `list`.
    void shows(std::size_t at, const std::vector<std::uint32_t>& list);

private:
    const std::vector<render::MeshSkin::Bind>& binds(const std::vector<std::uint32_t>& list);
    std::vector<std::uint32_t> channels(const std::vector<std::uint32_t>& list) const;
    std::size_t vectors(const std::vector<base::Vec3>&, std::size_t first, std::size_t count, bool box);
    void weights(const content::Clip&, Json& out);

    const ModelAsset& model_;
    Json& doc_;
    Accessor accessor_;
    std::map<std::vector<std::uint32_t>, std::vector<render::MeshSkin::Bind>> binds_;
    std::vector<std::vector<render::MeshSkin::Bind>> skins_;
    std::vector<std::size_t> nodeOf_;  // By joint.
    std::vector<std::pair<std::size_t, std::vector<std::uint32_t>>> shaped_;  // Nodes whose meshes have shapes, with their channels.
};
}
