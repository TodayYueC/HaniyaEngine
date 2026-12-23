// Objects of a scene file as entities of the world, before the first step.
#include <haniya/runtime/Session.hpp>
#include <haniya/script/ModelParts.hpp>
#include <algorithm>
#include <cmath>

namespace haniya::runtime {
namespace {
using world::Vec3;

const std::array<float, 4> white{1, 1, 1, 1};

base::Quat unit(base::Quat q) {
    const float n = base::norm(q);
    return {q.x / n, q.y / n, q.z / n, q.w / n};
}

// Applies what a person changed. `note` hears of values that the model has changed since.
struct Edited {
    const std::vector<MemberEdit>* edits;
    const std::function<void(const std::string&)>& note;

    const MemberEdit* of(std::string_view field, const std::array<float, 4>& now) const {
        if (!edits) return nullptr;
        const auto it = std::find_if(edits->begin(), edits->end(), [&](const MemberEdit& e) { return e.field == field; });
        if (it == edits->end()) return nullptr;
        const bool same = std::equal(now.begin(), now.end(), it->base.begin(), [](float a, float b) { return std::abs(a - b) <= 1e-5f * std::max({1.f, std::abs(a), std::abs(b)}); });
        if (!same && !it->pinned) note("its " + it->field + " was changed by hand and by its generator; the change by hand is used");
        return &*it;
    }
};

world::Transform edited(world::Transform t, const Edited& edits) {
    if (const auto* e = edits.of("translation", {t.position.x, t.position.y, t.position.z, 0})) t.position = {e->edited[0], e->edited[1], e->edited[2]};
    if (const auto* e = edits.of("rotation", {t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w})) t.rotation = {e->edited[0], e->edited[1], e->edited[2], e->edited[3]};
    if (const auto* e = edits.of("scale", {t.scale.x, t.scale.y, t.scale.z, 0})) t.scale = {e->edited[0], e->edited[1], e->edited[2]};
    return t;
}
}  // namespace

Status Session::placeScene() {
    if (!scene_) return {};
    const auto& scene = *scene_;
    const auto make = [&](const SceneObject& object, const std::string& member, const world::Transform& local, std::optional<world::EntityHandle> parent) -> Result<world::EntityHandle> {
        auto made = world_.create();
        if (auto* error = std::get_if<Error>(&made)) return *error;
        const auto entity = std::get<world::EntityHandle>(made);
        if (auto error = world_.setTransform(entity, local)) return *error;
        if (parent) if (auto error = world_.setParent(entity, parent, false)) return *error;
        world::Origin origin;
        origin.scene = scene.id.text();
        origin.object = object.id.text();
        origin.member = member;
        origin.location = scene.path;
        if (auto error = world_.add(entity, std::move(origin))) return *error;
        sceneEntities_.try_emplace({object.id.text(), member}, entity);
        sceneEntities_.try_emplace({object.name, member}, entity);
        return entity;
    };
    std::map<ObjectId, world::EntityHandle> placed;
    std::set<MemberKey> used;
    std::int32_t order = 0;
    for (const auto& object : scene.objects) {
        const auto where = scene.path + ": object \"" + object.name + "\"";
        auto root = make(object, {}, object.local, object.parent ? std::optional{placed.at(*object.parent)} : std::nullopt);
        if (auto* error = std::get_if<Error>(&root)) return Error{error->code, where, error->message};
        const auto entity = std::get<world::EntityHandle>(root);
        placed.emplace(object.id, entity);
        if (object.camera) if (auto error = world_.add(entity, *object.camera)) return error;
        if (object.light) if (auto error = world_.add(entity, *object.light)) return error;
        if (!object.asset) continue;
        auto asset = shownAsset(manifest_, *object.asset);
        if (auto* error = std::get_if<Error>(&asset)) return Error{error->code, where, error->message};
        const auto& shown = std::get<ShownAsset>(asset);
        const auto model = host_->model(shown.content);
        if (!model) return Error{ErrorCode::MissingInput, where + " engine.Visual.asset", "no model named " + shown.content + " is defined"};
        if (auto error = placeModel(object, entity, *model, shown.member, order, make, used)) return Error{error->code, where, error->path + ": " + error->message};
        ++order;
    }
    const auto unused = [&](const MemberKey& key) {
        if (used.contains(key)) return;
        const auto object = std::find_if(scene.objects.begin(), scene.objects.end(), [&](const SceneObject& o) { return o.id == key.first; });
        warn(scene.path + ": " + object->name + " has no member " + key.second + " any more; what was changed there by hand stays in the file");
    };
    for (const auto& [key, edits] : scene.edits) unused(key);
    if (manifest_.entry.empty()) return addDefaults();
    return {};
}

Status Session::placeModel(const SceneObject& object, world::EntityHandle root, const script::Host::Model& model, const std::string& only, std::int32_t order,
                           const MakeEntity& make, std::set<MemberKey>& used) {
    const auto& scene = *scene_;
    const auto& nodes = model.model->nodes;
    std::vector<char> hidden(nodes.size(), !object.visible), inside(nodes.size(), only.empty());
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto parent = nodes[i].parent;
        const auto edits = scene.edits.find({object.id, nodes[i].key});
        if (parent >= 0 && hidden[std::size_t(parent)]) hidden[i] = 1;
        if (edits != scene.edits.end())
            for (const auto& e : edits->second) if (e.field == "visible" && e.edited[0] == 0) hidden[i] = 1;
        if (nodes[i].key == only) inside[i] = 1;
    }
    if (!only.empty() && std::find(inside.begin(), inside.end(), 1) == inside.end()) return Error{ErrorCode::MissingInput, only, "the model has no such member"};
    // An object that shows one member stands where the member stood, so only its meshes count.
    const auto parts = script::modelParts(*model.model);
    std::vector<world::EntityHandle> entities(parts.size(), root);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto& part = parts[i];
        const auto& node = nodes[std::size_t(part.node)];
        const MemberKey member{object.id, node.key};
        if (!inside[std::size_t(part.node)]) continue;
        const auto it = scene.edits.find(member);
        const std::function<void(const std::string&)> note = [&](const std::string& what) { warn(scene.path + ": " + object.name + "/" + node.key + ": " + what); };
        const Edited edits{it == scene.edits.end() ? nullptr : &it->second, note};
        if (edits.edits) used.insert(member);
        auto entity = root;
        if (only.empty() || part.name != only) {
            auto local = part.isNode ? edited(part.local, edits) : part.local;
            if (part.parent < 0 && !object.flat && model.model->facts.units == "pixel") local.scale = local.scale * .01f;
            auto made = make(object, part.name, local, part.parent < 0 ? root : entities[std::size_t(part.parent)]);
            if (auto* error = std::get_if<Error>(&made)) return *error;
            entity = std::get<world::EntityHandle>(made);
        }
        entities[i] = entity;
        if (part.mesh < 0 || (only.empty() && scene.extracted.contains(member))) continue;
        render::MeshInstance instance;
        instance.mesh = model.meshes[std::size_t(part.mesh)];
        const auto& materials = model.model->meshes[std::size_t(part.mesh)].materials;
        for (std::size_t slot = 0; slot < materials.size(); ++slot) instance.materials[slot] = model.materials[materials[slot]];
        if (hidden[std::size_t(part.node)]) instance.layers = 0;
        if (const auto* e = edits.of("tint", white)) instance.tint = {e->edited[0], e->edited[1], e->edited[2], e->edited[3]};
        if (auto error = render::validate(instance, resources_)) return error;
        if (auto error = world_.add(entity, std::move(instance))) return error;
        if (object.flat) if (auto error = world_.add(entity, render::Canvas{0, order})) return error;
    }
    return {};
}

// Without modules nobody else could add a camera, so a scene that has none is shown whole.
Status Session::addDefaults() {
    world_.updateTransforms();
    Vec3 low{INFINITY, INFINITY, INFINITY}, high = low * -1.f;
    if (auto error = world_.each<const render::MeshInstance>([&](world::EntityHandle entity, const render::MeshInstance& m) {
            const auto* place = world_.cachedTransform(entity);
            if (!place) return;
            for (const auto& box : resources_.rangeBounds(m.mesh))
                for (int corner = 0; corner < 8; ++corner) {
                    const auto p = place->point({corner & 1 ? box.high.x : box.low.x, corner & 2 ? box.high.y : box.low.y, corner & 4 ? box.high.z : box.low.z});
                    low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                    high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
                }
        })) return error;
    const bool flat = std::all_of(scene_->objects.begin(), scene_->objects.end(), [](const SceneObject& o) { return o.flat; });
    const auto add = [&](const world::Transform& place, auto component) -> Status {
        auto made = world_.create();
        if (auto* error = std::get_if<Error>(&made)) return *error;
        const auto entity = std::get<world::EntityHandle>(made);
        if (auto error = world_.setTransform(entity, place)) return error;
        return world_.add(entity, std::move(component));
    };
    if (!flat && !world_.count<render::Light>()) {
        render::Light sun;
        sun.intensity = 2;
        sun.castShadows = true;
        if (auto error = add({{}, unit({-.4f, .3f, .15f, .85f}), {1, 1, 1}}, sun)) return error;
    }
    if (world_.count<render::Lens>()) return {};
    render::Lens lens;
    world::Transform place;
    if (flat) {
        lens.orthographic = true;
        lens.height = float(manifest_.window.height);
        place.position = {float(manifest_.window.width) / 2, -float(manifest_.window.height) / 2, 100};
        return add(place, lens);
    }
    if (!(low.x <= high.x)) low = {-1, -1, -1}, high = {1, 1, 1};
    const auto center = (low + high) * .5f;
    const float radius = std::max(length(high - low) * .5f, 1e-3f), distance = radius / std::sin(lens.fovY / 2);
    // From the front, a little to the right and above: 30 degrees around, 20 down.
    const base::Quat around{0, std::sin(.2618f), 0, std::cos(.2618f)}, down{-std::sin(.17453f), 0, 0, std::cos(.17453f)};
    place.rotation = unit(around * down);
    place.position = center + place.matrix().axis[2] * distance;
    lens.nearPlane = distance * .01f;
    lens.farPlane = distance + radius * 4;
    return add(place, lens);
}

std::optional<world::EntityHandle> Session::sceneEntity(std::string_view object, std::string_view member) const {
    const auto it = sceneEntities_.find({std::string(object), std::string(member)});
    if (it == sceneEntities_.end() || !world_.alive(it->second)) return {};
    return it->second;
}

void Session::warn(const std::string& text) const {
    if (callbacks_.warn) callbacks_.warn(text);
}
}
