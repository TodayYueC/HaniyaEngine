// What tools ask about placed objects: their fields, their places and what there is.
#include "PlacedFields.hpp"
#include <algorithm>

namespace haniya::runtime {
PlacedThing Placement::about(const Shown& shown) const {
    PlacedThing out{shown.object.id, shown.object.name, shown.content, shown.only};
    out.automatic = !scene_ || std::none_of(scene_->objects.begin(), scene_->objects.end(), [&](const SceneObject& o) { return o.id == shown.object.id; });
    return out;
}

Result<PlacedThing> Placement::thing(std::string_view object) const {
    const auto found = names_.find(object);
    if (found == names_.end()) return Error{ErrorCode::MissingInput, std::string(object), "the scene has no such object"};
    return about(*found->second);
}

Result<world::Transform> Placement::placeOf(std::string_view object, std::string_view member) {
    const auto found = names_.find(object);
    if (found == names_.end()) return Error{ErrorCode::MissingInput, std::string(object), "the scene has no such object"};
    auto made = edited(*found->second);
    if (auto* error = std::get_if<Error>(&made)) return *error;
    const auto& parts = std::get<std::vector<Part>>(made);
    const auto part = std::find_if(parts.begin(), parts.end(), [&](const Part& p) { return p.member == member; });
    if (part == parts.end()) return Error{ErrorCode::MissingInput, std::string(object) + "/" + std::string(member), "there is no such member"};
    base::Affine place;
    for (auto at = std::int32_t(part - parts.begin()); at >= 0; at = parts[std::size_t(at)].parent) place = parts[std::size_t(at)].local.matrix() * place;
    if (auto whole = world::Transform::decompose(place)) return *whole;
    return Error{ErrorCode::Unsupported, std::string(object) + "/" + std::string(member), "a parent that is scaled unevenly skews it, which the transform of an object of its own cannot hold; detach it instead"};
}

Result<FieldState> Placement::field(std::string_view object, std::string_view member, const std::string& name) {
    const auto found = names_.find(object);
    if (found == names_.end()) return Error{ErrorCode::MissingInput, std::string(object), "the scene has no such object"};
    auto code = partsOf(*found->second), now = edited(*found->second);
    if (auto* error = std::get_if<Error>(&code)) return *error;
    if (auto* error = std::get_if<Error>(&now)) return *error;
    FieldState out;
    const auto read = [&](const std::vector<Part>& parts, std::optional<schema::Value>& to) {
        const auto part = std::find_if(parts.begin(), parts.end(), [&](const Part& p) { return p.owner == member || (member.empty() && p.member.empty()); });
        if (part == parts.end()) return false;
        out.location = part->location;
        to = fieldOf(*part, name, host_);
        return true;
    };
    if (!read(std::get<std::vector<Part>>(code), out.code)) return Error{ErrorCode::MissingInput, std::string(object) + "/" + std::string(member), "there is no such member"};
    if (!read(std::get<std::vector<Part>>(now), out.now) && name == "deleted") out.now = true;
    return out;
}

Result<std::vector<PlacedThing>> Placement::placed() {
    std::vector<PlacedThing> out;
    for (const auto& shown : shown_) {
        auto parts = edited(*shown);
        if (auto* error = std::get_if<Error>(&parts)) return *error;
        auto thing = about(*shown);
        for (const auto& p : std::get<std::vector<Part>>(parts)) {
            PlacedMember member{p.member, p.location, p.local, p.moves || p.member.empty(), p.mesh.has_value(), p.light.has_value(), p.lens.has_value(), !p.hidden};
            for (const auto& c : p.components) member.components.push_back(c.name);
            member.owner = p.owner;
            member.parent = p.parent;
            thing.members.push_back(std::move(member));
        }
        out.push_back(std::move(thing));
    }
    return out;
}
}
