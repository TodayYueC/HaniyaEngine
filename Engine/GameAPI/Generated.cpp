#include "Generated.hpp"
#include <haniya/base/Digest.hpp>
#include <algorithm>
#include <set>

namespace haniya::gameapi {
namespace r = render;

std::string generatedKey(const content::Product& product) {
    // Source paths cannot contain NUL. Changes to an input invalidate its consumers.
    return std::string(1, '\0') + product.id.text() + base::hex(product.fingerprint);
}

base::Result<Imported> stageProduct(const content::Product& product, const std::string& name,
                                    r::Resources::Transaction& transaction) {
    const auto* model = std::get_if<content::ModelAsset>(product.value.get());
    if (!model || model->meshes.size() != 1 || model->nodes.size() != 1 ||
        model->nodes[0].local != base::Affine{} || model->nodes[0].meshes != std::vector<std::uint32_t>{0})
        return base::Error{base::ErrorCode::InvalidValue, name, "expected a single untransformed model part"};
    auto uploaded = content::upload(*model, transaction, name);
    if (auto* error = std::get_if<base::Error>(&uploaded)) return *error;
    auto& handles = std::get<content::Uploaded>(uploaded);
    Imported entry;
    entry.mesh = handles.meshes[0];
    entry.bounds = r::bounds(model->meshes[0].data);
    for (auto index : model->meshes[0].materials) entry.materials.push_back(handles.materials[index]);
    entry.textures = std::move(handles.textures);
    return entry;
}

r::Status refreshGenerated(r::World& world, r::Resources& resources, ModelCache& cache,
                           const std::map<std::string, Revision>& revisions) {
    if (revisions.empty()) return {};
    auto tx = resources.begin();
    ModelCache additions;
    std::map<std::uint32_t, std::pair<const Imported*, const Imported*>> replacements;
    for (const auto& [key, revision] : revisions) {
        auto old = cache.find(key);
        if (old == cache.end() || !resources.mesh(old->second.mesh)) continue;
        auto& pair = replacements[old->second.mesh.slot];
        pair.first = &old->second;
        if (!revision.next) continue;
        auto result = stageProduct(*revision.next, revision.name, tx);
        if (auto* error = std::get_if<base::Error>(&result)) return *error;
        auto it = additions.emplace(generatedKey(*revision.next), std::get<Imported>(std::move(result))).first;
        pair.second = &it->second;
    }
    if (replacements.empty()) return {};

    // Build the entire patch before committing. A material overridden on an
    // instance keeps its handle, and transforms, animation and tint are untouched.
    std::vector<std::pair<r::EntityHandle, r::MeshInstance>> patch;
    std::set<std::uint32_t> retained;
    r::Status failure;
    if (world.componentName<r::MeshInstance>()) {
        auto error = world.each<const r::MeshInstance>([&](r::EntityHandle entity, const r::MeshInstance& current) {
            auto found = replacements.find(current.mesh.slot);
            auto draw = current;
            if (found != replacements.end() && found->second.first->mesh == current.mesh) {
                const auto [from, to] = found->second;
                if (!to || to->materials.size() != from->materials.size()) {
                    failure = base::Error{base::ErrorCode::Conflict, resources.name(current.mesh),
                                          "cannot remove or reshape the slots of a live generated mesh"};
                    return;
                }
                draw.mesh = to->mesh;
                for (std::size_t i = 0; i < from->materials.size(); ++i)
                    if (draw.materials[i] == from->materials[i]) draw.materials[i] = to->materials[i];
                patch.emplace_back(entity, draw);
            }
            for (std::size_t i = 0; i < draw.materials.size(); ++i)
                if (const auto material = draw.materials[i]) retained.insert(material.slot);
        });
        if (error) return error;
    }
    if (failure) return failure;
    if (auto error = tx.commit()) return error;
    for (const auto& [entity, draw] : patch) *world.find<r::MeshInstance>(entity) = draw;
    for (const auto& [slot, pair] : replacements) {
        const auto& old = *pair.first;
        (void)resources.release(old.mesh);
        for (auto material : old.materials)
            if (!retained.contains(material.slot)) (void)resources.release(material);
        // A live override can still reference an old image. Resources protects it.
        for (auto texture : old.textures) (void)resources.release(texture);
    }
    for (const auto& [key, revision] : revisions) cache.erase(key);
    cache.merge(additions);
    return {};
}
}
