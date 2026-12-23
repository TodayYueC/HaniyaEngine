// What scripts place at the start of the game and never touch again: work that a scene could take over.
#include "Release.hpp"
#include <algorithm>
#include <tuple>

namespace haniya::cook {
namespace {
constexpr int steps = 60;  // A second of most games; what moves or goes later is worth a look all the same.

struct Seen {
    base::Affine place;
    std::optional<render::MeshInstance> mesh;
    std::optional<render::Light> light;
    std::string location;
};
std::map<std::uint32_t, std::pair<world::EntityHandle, Seen>> look(runtime::Session& session) {
    std::map<std::uint32_t, std::pair<world::EntityHandle, Seen>> out;
    auto& world = session.world();
    world.updateTransforms();
    for (std::uint32_t slot = 0; slot < world.slotCount(); ++slot) {
        const auto entity = world.live(slot);
        const auto* origin = entity ? world::originOf(world, *entity) : nullptr;
        if (!origin || origin->module.empty()) continue;  // Placed by a scene.
        const auto* mesh = world.find<render::MeshInstance>(*entity);
        const auto* light = world.find<render::Light>(*entity);
        const auto* place = world.cachedTransform(*entity);
        if ((!mesh && !light) || !place) continue;
        Seen seen{*place, {}, {}, origin->location};
        if (mesh) seen.mesh = *mesh;
        if (light) seen.light = *light;
        out.emplace(slot, std::pair{*entity, std::move(seen)});
    }
    return out;
}
bool same(const std::optional<render::MeshInstance>& a, const std::optional<render::MeshInstance>& b) {
    return a.has_value() == b.has_value() && (!a || std::tie(a->mesh, a->tint, a->params, a->layers) == std::tie(b->mesh, b->tint, b->params, b->layers)) && (!a || a->materials == b->materials);
}
}  // namespace

Result<std::vector<Standing>> standingObjects(runtime::Session& session) {
    if (auto stepped = session.step(); auto* error = std::get_if<Error>(&stepped)) return *error;
    auto first = look(session);
    if (first.empty()) return std::vector<Standing>{};
    for (int i = 1; i < steps; ++i) if (auto stepped = session.step(); auto* error = std::get_if<Error>(&stepped)) return *error;
    const auto last = look(session);
    std::map<std::string, std::size_t> counts;
    for (const auto& [slot, was] : first) {
        const auto now = last.find(slot);
        if (now == last.end() || !(now->second.first == was.first) || !(now->second.second.place == was.second.place) || !same(now->second.second.mesh, was.second.mesh) ||
            !content::same(now->second.second.light, was.second.light)) continue;
        ++counts[was.second.location];
    }
    std::vector<Standing> out;
    for (const auto& [location, count] : counts) out.push_back({location, count});
    std::stable_sort(out.begin(), out.end(), [](const Standing& a, const Standing& b) { return a.count > b.count; });
    return out;
}
}
