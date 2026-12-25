// Scenes inside of scenes: what an object shows when it shows another scene.
#include "Expander.hpp"
#include <algorithm>

namespace haniya::runtime {
std::vector<std::string> objectPaths(const Scene& scene) {
    std::vector<std::string> out;
    std::map<ObjectId, std::string> paths;
    std::map<std::string, int, std::less<>> taken;
    for (const auto& object : scene.objects) {
        const auto path = object.parent ? paths.at(*object.parent) + "/" + object.name : object.name;
        auto own = path;
        for (auto n = ++taken[path]; n > 1 && taken.contains(own = path + "#" + std::to_string(n)); ++n) {}
        if (own != path) ++taken[own];
        paths.emplace(object.id, own);
        out.push_back(std::move(own));
    }
    return out;
}

std::int32_t Expander::orderAfter(const Parts& parts, std::int32_t order) {
    for (const auto& part : parts) if (part.canvas) order = std::max(order, part.canvas->order + 1);
    return order;
}

// What shows a scene can give all of it a look, where that says something.
Status Expander::dress(Part& part, const Look& look) const {
    if (!part.mesh) return {};
    const render::MeshInstance plain;
    if (look.mesh.tint != plain.tint) part.mesh->tint = look.mesh.tint;
    if (look.mesh.params != plain.params) part.mesh->params = look.mesh.params;
    if (look.mesh.layers != plain.layers) part.mesh->layers = look.mesh.layers;
    part.mesh->castShadows = part.mesh->castShadows && look.mesh.castShadows;
    part.mesh->pickable = part.mesh->pickable && look.mesh.pickable;
    if (look.materials.empty()) return {};
    part.materials = look.materials;
    return wear(*part.mesh, part.materials);
}

Status Expander::addFile(Parts& out, std::int32_t under, const std::string& prefix, const Scene& scene, const Look& look, std::int32_t order) {
    const auto paths = objectPaths(scene);
    std::map<ObjectId, std::int32_t> places;
    std::map<std::string, std::string, std::less<>> maps;  // Paths of the objects that show all of something, by what they show.
    for (std::size_t i = 0; i < paths.size(); ++i)
        if (const auto& o = scene.objects[i]; !o.content.empty() && o.only.empty()) maps.try_emplace(o.content, paths[i]);
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto& object = scene.objects[i];
        const auto path = prefix.empty() ? paths[i] : prefix + "/" + paths[i];
        Notes notes;
        auto made = edited(&scene, {object, scene.path, order}, notes);
        if (auto* error = std::get_if<Error>(&made)) return *error;
        auto& parts = std::get<Parts>(made);
        order = orderAfter(parts, order);
        const auto base = std::int32_t(out.size());
        std::set<std::string_view> own;
        for (const auto& part : parts) own.insert(part.member);
        // What an object refers to is named from the object, or from the map that it was copied out of.
        const auto rename = [&](std::string& member) {
            if (member.empty()) return;
            if (member == object.only) member = path;
            else if (const auto map = maps.find(object.content); own.contains(member) || map == maps.end()) member = path + "/" + member;
            else member = (prefix.empty() ? "" : prefix + "/") + map->second + "/" + member;
        };
        for (auto& part : parts)
            for (auto& c : part.components)
                for (auto& [field, value] : c.fields) if (auto* member = std::get_if<content::SceneMember>(&value)) rename(member->key);
        for (auto& part : parts) {
            const bool root = part.parent < 0;
            if (part.skeleton >= 0) part.skeleton += base;
            part.parent = !root ? base + part.parent : object.parent ? places.at(*object.parent) : under;
            part.moves = part.moves || root;
            part.owner = root || part.owner.empty() ? path : path + "/" + part.owner;
            part.member = root ? path : path + "/" + part.member;
            if (auto error = dress(part, look)) return Error{error->code, part.location, part.member + ": " + error->path + ": " + error->message};
            out.push_back(std::move(part));
        }
        places.emplace(object.id, base);
    }
    return {};
}

Status Expander::addNested(Parts& out, std::int32_t under, const std::string& prefix, const std::string& scene, const Look& look, const std::string& location, std::int32_t order) {
    const auto value = host_.content(scene);
    if (const auto* file = std::get_if<Scene>(value.get())) return addFile(out, under, prefix, *file, look, order);
    Parts parts(1);
    if (auto error = addMap(parts, {{}, location, order}, std::get<content::SceneAsset>(*value))) return error;
    const auto base = std::int32_t(out.size()) - 1;
    for (std::size_t i = 1; i < parts.size(); ++i) {
        auto& part = parts[i];
        part.parent = part.parent == 0 ? under : base + part.parent;
        if (part.skeleton >= 0) part.skeleton = part.skeleton == 0 ? under : base + part.skeleton;
        part.member = prefix + "/" + part.member, part.owner = prefix + "/" + part.owner;
        for (auto& c : part.components)
            for (auto& [field, member] : c.fields)
                if (auto* to = std::get_if<content::SceneMember>(&member); to && !to->key.empty()) to->key = prefix + "/" + to->key;
        if (auto error = dress(part, look)) return Error{error->code, part.location, part.member + ": " + error->path + ": " + error->message};
        out.push_back(std::move(part));
    }
    return {};
}

Result<Parts> Expander::whole(const std::string& scene) {
    SceneObject object;
    object.name = object.content = scene;
    auto made = code({std::move(object), scene, 0});
    if (auto* parts = std::get_if<Parts>(&made)) hide(*parts);
    return made;
}
}
