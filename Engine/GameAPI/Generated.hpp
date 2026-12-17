#pragma once
#include <haniya/content/Graph.hpp>
#include <haniya/render/Components.hpp>

namespace haniya::gameapi {
struct Imported {
    render::MeshHandle mesh;
    std::vector<render::MaterialHandle> materials;
    render::Bounds bounds;
    std::vector<render::TextureHandle> textures;
};
using ModelCache = std::map<std::string, Imported, std::less<>>;

std::string generatedKey(const content::Product& product);
base::Result<Imported> stageProduct(const content::Product&, const std::string& name, render::Resources::Transaction&);

struct Revision {
    const content::Product* next;
    std::string name;
};

// A null replacement means a product was removed. Do not orphan a live instance.
render::Status refreshGenerated(render::World&, render::Resources&, ModelCache&,
                               const std::map<std::string, Revision>& revisions);
}
