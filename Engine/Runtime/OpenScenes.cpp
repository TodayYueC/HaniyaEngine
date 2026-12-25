#include "OpenScenes.hpp"
#include <algorithm>
#include <charconv>
#include <utility>

namespace haniya::runtime {
OpenScenes::OpenScenes(world::World& world, render::Resources& resources, script::Host& host, const ProjectManifest& manifest, const std::optional<Scene>& start,
                       std::function<void(const std::string&)> warn)
    : world_(world), resources_(resources), host_(host), manifest_(manifest), start_(start), warn_(warn),
      first_(world, resources, host, start,
             {.maps = true, .follows = !manifest.built, .defaults = manifest.entry.empty(), .width = float(manifest.window.width), .height = float(manifest.window.height)}, warn),
      expander_(host, std::move(warn)) {}

Status OpenScenes::start() { return first_.place(); }

std::optional<Scene> OpenScenes::read(const std::string& name) const {
    const auto value = host_.content(name);
    if (!value) return {};
    if (const auto* file = std::get_if<Scene>(value.get())) return *file;
    // A map of defineScene is a scene with one object that shows it.
    Scene out;
    out.id = *SceneId::decode(mapObject("scene").text());
    out.path = name;
    for (const auto& map : host_.scenes()) if (map.key == name && !map.location.empty()) out.path = map.location;
    SceneObject object{mapObject(name)};
    object.name = object.content = name;
    out.objects.push_back(std::move(object));
    return out;
}

Result<world::EntityHandle> OpenScenes::open(const script::Host::SceneWork& work) {
    if (work.parent && !world_.alive(*work.parent)) return Error{ErrorCode::StaleHandle, work.name, "the entity that it was to hang on is gone"};
    auto made = std::make_unique<Opened>(Opened{work.id, work.name, 1});
    const auto taken = [&](int copy) {
        return (copy == 1 && host_.startOpen() == work.name) || std::any_of(opened_.begin(), opened_.end(), [&](const auto& o) { return o->name == work.name && o->copy == copy; });
    };
    while (taken(made->copy)) ++made->copy;
    made->scene = read(work.name);
    auto root = world_.create();
    if (auto* error = std::get_if<Error>(&root)) return *error;
    const auto top = std::get<world::EntityHandle>(root);
    const auto failed = [&](Error error) {
        (void)world_.destroy(top);  // With what is placed already.
        return error;
    };
    if (auto error = world_.setTransform(top, work.place)) return failed(*error);
    if (work.parent) if (auto error = world_.setParent(top, work.parent, false)) return failed(*error);
    world::Origin origin;
    origin.scene = made->scene->id.text();
    origin.member = work.name;
    origin.location = work.location;
    if (auto error = world_.add(top, std::move(origin))) return failed(*error);
    made->placement = std::make_unique<Placement>(world_, resources_, host_, made->scene, Placement::Setting{.root = top, .copy = made->copy, .follows = !manifest_.built}, warn_);
    if (auto error = made->placement->place()) return failed(*error);
    made->root = top;
    opened_.push_back(std::move(made));
    return top;
}

Status OpenScenes::close(std::uint64_t id) {
    const auto it = std::find_if(opened_.begin(), opened_.end(), [&](const auto& o) { return o->id == id; });
    Status error;  // One that never came into the world has nothing to remove.
    if (!id) error = first_.remove();
    else if (it != opened_.end()) error = (*it)->placement->remove();
    if (it != opened_.end()) opened_.erase(it);
    host_.sceneGone(id);
    return error;
}

Status OpenScenes::settle() {
    std::vector<std::uint64_t> lost;  // With what they hung on.
    for (const auto& o : opened_) if (!world_.alive(o->root)) lost.push_back(o->id);
    for (const auto id : lost) if (auto error = close(id)) return error;
    for (const auto& work : host_.sceneWork()) {
        if (work.close) {
            if (auto error = close(work.id)) return error;
            continue;
        }
        auto root = open(work);
        if (auto* error = std::get_if<Error>(&root)) {
            host_.sceneFailed(work.id, *error);
            continue;
        }
        for (const auto id : host_.sceneOpened(work.id, std::get<0>(root))) if (auto error = close(id)) return error;
    }
    return {};
}

Status OpenScenes::follow() {
    expander_.forget();
    if (auto error = first_.follow()) return error;
    std::vector<std::uint64_t> lost;
    for (auto& opened : opened_) {
        if (auto scene = read(opened->name)) {
            opened->scene = std::move(scene);
            if (auto error = opened->placement->follow()) return error;
        } else {
            if (warn_) warn_("the scene " + opened->name + " is open and not a part of the project any more, so it was closed");
            lost.push_back(opened->id);
        }
    }
    for (const auto id : lost) if (auto error = close(id)) return error;
    return {};
}

std::optional<world::EntityHandle> OpenScenes::find(std::string_view object, std::string_view member) const {
    const auto sign = object.rfind('#');
    int copy = 0;
    if (sign != object.npos && sign == 32) {  // Names hold a sign too, but no id does.
        const auto end = object.data() + object.size();
        if (std::from_chars(object.data() + sign + 1, end, copy).ptr != end) copy = 0;
    }
    if (copy) object = object.substr(0, sign);
    if (copy <= 1) if (const auto found = first_.find(object, member)) return found;
    for (const bool any : {false, true})
        for (const auto& o : opened_)
            if (o->copy == std::max(copy, 1) || (any && !copy))
                if (const auto found = o->placement->find(object, member)) return found;
    return {};
}

std::optional<world::EntityHandle> OpenScenes::at(std::uint64_t scene, std::string_view path) const {
    if (scene == 0) return first_.at(path);
    const auto it = std::find_if(opened_.begin(), opened_.end(), [&](const auto& o) { return o->id == scene; });
    return it == opened_.end() ? std::nullopt : (*it)->placement->at(path);
}

Result<std::shared_ptr<const Parts>> OpenScenes::parts(const std::string& scene) {
    if (const auto turn = host_.contentTurn(); turn != std::exchange(turn_, turn)) parts_.clear();
    auto& known = parts_[scene];
    if (known) return known;
    auto made = expander_.whole(scene);
    if (auto* error = std::get_if<Error>(&made)) return *error;
    return known = std::make_shared<const Parts>(std::get<Parts>(std::move(made)));
}

Result<std::vector<EditState>> OpenScenes::examine(const std::string& name) {
    const auto scene = read(name);
    Placement look(world_, resources_, host_, scene, {}, warn_);
    if (auto error = look.examine()) return *error;
    return look.edits();
}
}
