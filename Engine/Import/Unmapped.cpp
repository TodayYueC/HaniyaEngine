// Parts without the texture coordinates that their material reads: one texel would colour them all over.
#include "Readers.hpp"
#include <algorithm>
#include <map>

namespace haniya::importers {
void leaveUnmapped(ModelAsset& model, std::vector<Loss>& losses) {
    const auto setOf = [&](const MaterialAsset& mat, const TextureSlot& slot) {
        const auto it = mat.data.uv.find(*materialTexture(slot.role));
        return it != mat.data.uv.end() && it->second.set == 1 ? 1u : 0u;
    };
    // The same material without what one or both sets of coordinates place. Other parts keep the material as it is.
    std::map<std::pair<std::uint32_t, unsigned>, std::uint32_t> bare;
    const auto without = [&](std::uint32_t slot, unsigned sets) {
        const auto [it, added] = bare.emplace(std::pair{slot, sets}, std::uint32_t(model.materials.size()));
        if (added) {
            auto copy = model.materials[slot];
            copy.key += sets == 1 ? "/withoutUv" : sets == 2 ? "/withoutUv1" : "/withoutUvs";
            std::erase_if(copy.textures, [&](const TextureSlot& t) {
                const bool gone = sets >> setOf(model.materials[slot], t) & 1u;
                if (gone) copy.data.uv.erase(*materialTexture(t.role));
                return gone;
            });
            model.materials.push_back(std::move(copy));
        }
        return it->second;
    };
    struct Told { std::string where; bool second{}; std::string material, roles; std::vector<std::string> parts; };
    std::map<std::uint32_t, Told> told;  // By the material they wear now.
    for (auto& part : model.meshes) {
        const unsigned missing = (part.data.uvs.empty() ? 1u : 0u) | (part.data.uvs1.empty() ? 2u : 0u);
        if (!missing || part.data.positions.empty()) continue;  // Without positions it has a layout of its own.
        for (auto& slot : part.materials) {
            const auto& mat = model.materials.at(slot);
            if (!mat.data.shader.empty()) continue;  // May place its textures by itself.
            unsigned sets = 0;
            std::string roles;
            for (const auto& t : mat.textures) {
                const unsigned set = 1u << setOf(mat, t);
                if (!(missing & set)) continue;
                sets |= set;
                roles += (roles.empty() ? "" : ", ") + t.role;
            }
            if (!sets) continue;
            const auto named = [](const auto& it) { return it.name.empty() ? it.key : it.name + " (" + it.key + ")"; };
            const auto was = slot;
            slot = without(was, sets);
            auto& each = told[slot];
            if (each.parts.empty()) each = {part.key, sets == 2, named(model.materials[was]), roles, {}};
            each.parts.push_back(named(part));
        }
    }
    for (const auto& [slot, each] : told) {
        std::string parts;
        for (const auto& name : each.parts) parts += (parts.empty() ? "" : ", ") + name;
        const bool many = each.parts.size() > 1;
        losses.push_back({each.where, std::string(many ? "the parts " : "the part ") + parts + (many ? " have no " : " has no ") + (each.second ? "second set of " : "") + "texture coordinates, so " +
                                          (many ? "they show" : "it shows") + " the material " + each.material + " without its textures: " + each.roles});
    }
}
}
