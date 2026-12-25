#include "Placement.hpp"
#include "PlacedFields.hpp"
#include <algorithm>
#include <cmath>

namespace haniya::runtime {
namespace {
using world::Vec3;

base::Quat unit(base::Quat q) {
    const float n = base::norm(q);
    return {q.x / n, q.y / n, q.z / n, q.w / n};
}
std::string below(const std::string& prefix, const std::string& name) { return prefix.empty() ? name : name.empty() ? prefix : prefix + "/" + name; }
}  // namespace

Placement::Placement(world::World& world, render::Resources& resources, script::Host& host, const std::optional<Scene>& scene, Setting setting,
                     std::function<void(const std::string&)> warn)
    : world_(world), resources_(resources), host_(host), scene_(scene), setting_(setting), warn_(warn), expander_(host, std::move(warn)) {}

Placement::Shown& Placement::add(SceneObject object, std::string location, std::int32_t order) {
    auto& shown = *shown_.emplace_back(std::make_unique<Shown>());
    shown.object = std::move(object);
    shown.location = std::move(location);
    shown.order = order;
    call(shown);
    return shown;
}

void Placement::call(Shown& shown) {
    names_.try_emplace(shown.object.id.text(), &shown);
    names_.try_emplace(shown.object.name, &shown);
}

Status Placement::place() {
    if (auto error = sceneObjects()) return error;
    if (auto error = newMaps(false)) return error;
    if (auto error = give()) return error;
    unusedEdits();
    if (!setting_.follows) for (auto& shown : shown_) shown->parts = {};
    if (scene_ && setting_.defaults) return addDefaults();
    return {};
}

Status Placement::remove() {
    gone_ = true;
    gifts_.clear();
    if (setting_.root) return world_.alive(*setting_.root) ? world_.destroy(*setting_.root) : Status{};
    for (const auto& shown : shown_) {
        const auto top = shown->entities.find({});
        if (shown->object.parent || top == shown->entities.end() || !world_.alive(top->second) || world_.parent(top->second)) continue;
        if (auto error = world_.destroy(top->second)) return error;
    }
    return {};
}

Status Placement::examine() {
    gone_ = true;
    if (auto error = sceneObjects()) return error;
    unusedEdits();
    return {};
}

// Objects of the scene file: new ones are placed, others take over what the file says about them now.
Status Placement::sceneObjects() {
    names_.clear();
    paths_.clear();
    if (!scene_) return {};
    std::int32_t order = 0;
    const auto paths = objectPaths(*scene_);
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto& object = scene_->objects[i];
        const auto same = std::find_if(shown_.begin(), shown_.end(), [&](const auto& s) { return s->object.id == object.id; });
        if (same == shown_.end()) {
            auto& shown = add(object, scene_->path, order);
            paths_.emplace(paths[i], &shown);
            if (auto error = placeAll(shown)) return error;
            order = Expander::orderAfter(shown.parts, order);
            continue;
        }
        auto& shown = **same;
        const bool moved = shown.object.parent != object.parent;
        shown.object = object;
        shown.location = scene_->path;
        shown.order = order;
        call(shown);
        paths_.emplace(paths[i], &shown);
        const auto root = shown.entities.at({});
        if (moved && world_.alive(root)) {
            const auto parent = object.parent ? std::optional{names_.at(object.parent->text())->entities.at({})} : setting_.root;
            if (!parent || world_.alive(*parent)) if (auto error = world_.setParent(root, parent, false)) return error;
        }
        if (auto error = update(shown)) return error;
        order = Expander::orderAfter(shown.parts, order);
    }
    // Scripts find a map by what defineScene returned, too. (Ids and names in the file come first.)
    for (const auto& shown : shown_)
        if (const auto& o = shown->object; !o.content.empty() && o.only.empty() && names_.contains(o.id.text())) names_.try_emplace(o.content, shown.get());
    return {};
}

Status Placement::newMaps(bool started) {
    if (!setting_.maps) return {};
    for (const auto& map : host_.scenes()) {
        const auto id = mapObject(map.key);
        // An object with the id of the map stands for it, also when it shows a file since it was detached.
        const auto stands = std::find_if(shown_.begin(), shown_.end(), [&](const auto& s) { return s->object.id == id; });
        const auto shows = [&](const auto& shown) { return shown->object.content == map.key && shown->object.only.empty(); };
        if (stands != shown_.end()) names_.try_emplace(map.key, stands->get());
        if (!map.scene->automatic || gone_ || stands != shown_.end() || std::any_of(shown_.begin(), shown_.end(), shows)) continue;
        SceneObject object{id};
        object.name = object.content = map.key;
        auto& shown = add(std::move(object), map.location, 0);
        if (auto error = placeAll(shown)) return error;
        if (started) warn(map.location + ": the scene " + map.key + " is in the world now");
    }
    return {};
}

Status Placement::placeAll(Shown& shown) {
    auto made = edited(shown);
    if (auto* error = std::get_if<Error>(&made)) return *error;
    auto parts = std::get<Parts>(std::move(made));
    Expander::hide(parts);
    shown.entities.reserve(parts.size());
    if (gone_) for (const auto& part : parts) shown.entities.emplace(part.member, world::EntityHandle{});
    else for (std::size_t i = 0; i < parts.size(); ++i) if (auto error = spawn(shown, parts, i)) return error;
    for (const auto& part : parts) giveLater(shown, nullptr, part);
    shown.parts = std::move(parts);
    return {};
}

Status Placement::follow() {
    notes_ = {};
    expander_.forget();
    gifts_.clear();
    if (auto error = sceneObjects()) return error;
    const auto maps = host_.scenes();
    for (auto it = shown_.begin(); it != shown_.end();) {
        auto& shown = **it;
        if (names_.contains(shown.object.id.text())) {  // One of the scene file.
            ++it;
            continue;
        }
        const auto map = std::find_if(maps.begin(), maps.end(), [&](const auto& m) { return m.scene->automatic && mapObject(m.key) == shown.object.id; });
        const auto elsewhere = [&](const auto& s) { return s.get() != &shown && s->object.content == map->key && s->object.only.empty(); };
        if (map == maps.end() || std::any_of(shown_.begin(), shown_.end(), elsewhere)) {
            if (const auto root = shown.entities.at({}); world_.alive(root)) if (auto error = world_.destroy(root)) return error;
            it = shown_.erase(it);
            continue;
        }
        SceneObject object{shown.object.id};
        object.name = object.content = map->key;
        const bool moved = shown.object.parent.has_value();
        shown.object = std::move(object);
        shown.location = map->location;
        if (moved && world_.alive(shown.entities.at({}))) if (auto error = world_.setParent(shown.entities.at({}), std::nullopt, false)) return error;
        call(shown);
        if (auto error = update(shown)) return error;
        ++it;
    }
    if (auto error = newMaps(true)) return error;
    if (auto error = give()) return error;
    unusedEdits();
    return {};
}

Status Placement::update(Shown& shown) {
    auto made = edited(shown);
    if (auto* error = std::get_if<Error>(&made)) return *error;
    auto parts = std::get<Parts>(std::move(made));
    Expander::hide(parts);
    std::unordered_map<std::string_view, std::size_t> before, now;
    for (std::size_t i = 0; i < shown.parts.size(); ++i) before.emplace(shown.parts[i].member, i);
    for (std::size_t i = 0; i < parts.size(); ++i) now.emplace(parts[i].member, i);
    const auto parentOf = [](const Parts& list, const Part& p) { return p.parent < 0 ? std::string_view{} : std::string_view(list[std::size_t(p.parent)].member); };
    std::vector<const Part*> given(parts.size());
    std::vector<char> touched(parts.size());
    // Before anything is destroyed: what stays may hang on something that goes.
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto old = before.find(parts[i].member);
        if (old == before.end()) continue;
        const auto& was = shown.parts[old->second];
        const auto entity = shown.entities.at(parts[i].member);
        if (!world_.alive(entity)) continue;  // The game destroyed it.
        if (const auto parent = parentOf(parts, parts[i]); i && parent != parentOf(shown.parts, was))
            if (const auto to = shown.entities.find(std::string(parent)); to != shown.entities.end() && world_.alive(to->second))
                if (auto error = world_.setParent(entity, to->second, false)) return error;
        if (auto error = change(entity, was, parts[i])) return error;
        given[i] = &was;
        touched[i] = 1;
    }
    for (const auto& was : shown.parts) {
        if (now.contains(was.member)) continue;
        const auto entity = shown.entities.extract(was.member);
        if (world_.alive(entity.mapped())) if (auto error = world_.destroy(entity.mapped())) return error;
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (before.contains(parts[i].member)) continue;
        if (!world_.alive(shown.entities.at(std::string(parentOf(parts, parts[i]))))) {  // Nothing to hang on: the game destroyed it.
            shown.entities.emplace(parts[i].member, world::EntityHandle{});
            continue;
        }
        if (auto error = spawn(shown, parts, i)) return error;
        touched[i] = 1;
    }
    for (std::size_t i = 0; i < parts.size(); ++i) if (touched[i]) giveLater(shown, given[i], parts[i]);
    shown.parts = std::move(parts);
    return {};
}

Status Placement::spawn(Shown& shown, const Parts& parts, std::size_t index) {
    const auto& part = parts[index];
    const auto wrong = [&](const Error& e) { return Error{e.code, part.location, below(shown.object.name, part.member) + ": " + e.path + ": " + e.message}; };
    if (shown.entities.contains(part.member)) return wrong({ErrorCode::Conflict, "name", "an object and a node of a model beside it have the same name"});
    std::optional<world::EntityHandle> parent;
    if (index) parent = shown.entities.at(parts[std::size_t(part.parent)].member);
    else parent = shown.object.parent ? std::optional{names_.at(shown.object.parent->text())->entities.at({})} : setting_.root;
    auto made = world_.create();
    if (auto* error = std::get_if<Error>(&made)) return wrong(*error);
    const auto entity = std::get<world::EntityHandle>(made);
    if (auto error = world_.setTransform(entity, part.local)) return wrong(*error);
    if (parent) if (auto error = world_.setParent(entity, parent, false)) return wrong(*error);
    world::Origin origin;
    origin.scene = scene_ ? scene_->id.text() : mapObject("scene").text();
    origin.object = shown.object.id.text() + (setting_.copy > 1 ? "#" + std::to_string(setting_.copy) : "");
    origin.member = part.member;
    origin.location = part.location;
    if (auto error = world_.add(entity, std::move(origin))) return wrong(*error);
    shown.entities.emplace(part.member, entity);
    if (part.mesh) {
        if (auto error = render::validate(*part.mesh, resources_)) return wrong(*error);
        if (auto error = world_.add(entity, *part.mesh)) return wrong(*error);
    }
    if (part.light) if (auto error = world_.add(entity, *part.light)) return wrong(*error);
    if (part.lens) if (auto error = world_.add(entity, *part.lens)) return wrong(*error);
    if (part.canvas) if (auto error = world_.add(entity, *part.canvas)) return wrong(*error);
    if (part.bone) if (auto error = world_.add(entity, *part.bone)) return wrong(*error);
    return {};
}

Status Placement::change(world::EntityHandle entity, const Part& was, const Part& now) {
    const auto put = [&](const auto& from, const auto& to, bool equal) -> Status {
        using T = typename std::decay_t<decltype(to)>::value_type;
        if (equal) return {};
        auto* has = world_.find<T>(entity);
        if (!to) return has ? world_.remove<T>(entity) : Status{};
        if (has) *has = *to;
        else if (!from) return world_.add(entity, *to);  // What the game took off stays off.
        return {};
    };
    if (now.mesh) if (auto error = render::validate(*now.mesh, resources_)) return Error{error->code, now.location, now.member + ": " + error->path + ": " + error->message};
    if (!(was.local == now.local)) if (auto error = world_.setTransform(entity, now.local)) return error;
    if (auto error = put(was.mesh, now.mesh, sameMesh(was.mesh, now.mesh))) return error;
    if (auto error = put(was.light, now.light, content::same(was.light, now.light))) return error;
    if (auto error = put(was.lens, now.lens, content::same(was.lens, now.lens))) return error;
    if (auto error = put(was.canvas, now.canvas, content::same(was.canvas, now.canvas))) return error;
    if (auto error = put(was.bone, now.bone, was.bone.has_value() == now.bone.has_value() && (!was.bone || was.bone->joint == now.bone->joint))) return error;
    auto* origin = world_.find<world::Origin>(entity);
    if (origin) origin->location = now.location;
    return {};
}

void Placement::giveLater(Shown& shown, const Part* was, const Part& now) {
    auto before = was ? was->components : std::vector<content::SceneComponent>{};
    if (before != now.components) gifts_.push_back({&shown, now.member, now.location, std::move(before), now.components});
}

Status Placement::give() {
    for (const auto& gift : gifts_) {
        auto* shown = gift.shown;
        const auto &name = gift.member, &location = gift.location;
        const auto &before = gift.before, &now = gift.now;
        const auto entity = shown->entities.at(name);
        if (!world_.alive(entity)) continue;
        const auto where = below(shown->object.name, name);
        const auto member = [&](const std::string& key) -> std::optional<world::EntityHandle> {
            // A copy of a part refers to what was copied with it, and otherwise to the map it is from.
            const auto own = shown->entities.find(key == shown->object.only ? std::string{} : key);
            if (own != shown->entities.end() && world_.alive(own->second)) return own->second;
            if (const auto moved = find(shown->object.id.text(), key)) return moved;
            if (!shown->object.only.empty()) if (const auto other = find(shown->object.content, key)) return other;
            warn(location + ": " + where + " refers to " + key + ", which is not there");
            return {};
        };
        for (const auto& c : before)
            if (std::none_of(now.begin(), now.end(), [&](const auto& n) { return n.name == c.name; })) host_.removeComponent(entity, c.name);
        for (const auto& c : now) {
            if (std::find(before.begin(), before.end(), c) != before.end()) continue;
            if (auto error = host_.setComponent(entity, c, member)) return Error{error->code, location, where + ": " + error->path + ": " + error->message};
        }
    }
    gifts_.clear();
    return {};
}

void Placement::unusedEdits() {
    if (!scene_) return;
    for (const auto& [key, edits] : scene_->edits) {
        if (notes_.used.contains(key)) continue;
        const auto owner = names_.find(key.first.text());
        const auto name = owner == names_.end() ? key.first.text() : owner->second->object.name;
        const auto why = owner == names_.end() ? "nothing places the object " + name + " any more" : name + " has no member " + key.second + " any more";
        warn(scene_->path + ": " + why + "; what was changed there by hand stays in the file");
        for (const auto& e : edits) notes_.edits.push_back({key.first, name, key.second, e.field, e.base, e.edited, {}, EditState::State::Gone, {}, why});
    }
}

// Without modules nobody else could add a camera, so a scene that has none is shown whole.
Status Placement::addDefaults() {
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
        lens.height = setting_.height;
        place.position = {setting_.width / 2, -setting_.height / 2, 100};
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

std::optional<world::EntityHandle> Placement::find(std::string_view object, std::string_view member) const {
    const auto shown = names_.find(object);
    if (shown == names_.end()) return {};
    const auto it = shown->second->entities.find(std::string(member));
    if (it != shown->second->entities.end()) return world_.alive(it->second) ? std::optional{it->second} : std::nullopt;
    if (const auto node = shown->second->entities.find("node/" + std::string(member)); node != shown->second->entities.end()) return world_.alive(node->second) ? std::optional{node->second} : std::nullopt;
    if (!scene_) return {};
    // What was detached from the code answers to the name it had there.
    const auto& id = shown->second->object.id;
    for (auto e = scene_->extracted.lower_bound({id, {}}); e != scene_->extracted.end() && e->first.first == id; ++e) {
        const auto& was = e->first.second;
        if (!member.starts_with(was) || (member.size() > was.size() && member[was.size()] != '/')) continue;
        const auto group = was.rfind('/');
        return find(e->second.text(), "node/" + std::string(member.substr(group == was.npos ? 0 : group + 1)));
    }
    return {};
}

std::optional<world::EntityHandle> Placement::at(std::string_view path) const {
    for (auto end = path.size(); end != path.npos; end = end ? path.rfind('/', end - 1) : path.npos) {
        const auto shown = paths_.find(path.substr(0, end));
        if (shown != paths_.end()) return find(shown->second->object.id.text(), end == path.size() ? std::string_view{} : path.substr(end + 1));
    }
    // A map stands alone in its scene and needs no name.
    for (const auto& shown : shown_) if (shown->object.id == mapObject(shown->object.content)) if (const auto found = find(shown->object.id.text(), path)) return found;
    return {};
}
}
