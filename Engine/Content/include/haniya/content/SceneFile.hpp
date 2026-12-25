#pragma once
// A scene file as content: what tools save, with the content its objects show by key. A game shows it, other scenes
// show it as an object of theirs, and a release has it without the text it was read from.
#include <haniya/content/Object.hpp>
#include <haniya/schema/Registry.hpp>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace haniya::content {
struct FileObject {
    base::ObjectId id = *base::ObjectId::decode("ffffffffffffffffffffffffffffffff");
    std::string name{};
    std::optional<base::ObjectId> parent{};
    bool flat = false;        // 2D: pixels, x to the right and y down, clockwise angles.
    world::Transform local{}; // In world axes, y up.
    std::optional<base::AssetId> asset{};
    std::string content{}, only{};  // What `asset` stands for: the key of content, and the member of it when it is a part only.
    bool visible = true;
    std::optional<render::Lens> camera{};
    std::optional<render::Light> light{};
};

// What a person changed on a member of an object's model or scene. It is used whatever the code or the
// file says now; `base` is what that said at the time. Fields are "translation", "rotation", "scale",
// "tint", "visible", "deleted", "material" (the key of its content, for all slots), "material/2" (for
// one), "component:Health" (whether it has it) and "component:Health/points" (one of its fields).
struct MemberEdit {
    std::string field;
    schema::Value base, edited;
    bool pinned = false;     // It is to stay even when the code changes there.
};
using MemberKey = std::pair<base::ObjectId, std::string>;  // "window/3"

struct SceneFile {
    base::SceneId id = *base::SceneId::decode("ffffffffffffffffffffffffffffffff");
    std::string path{};
    std::string digest{};
    std::vector<FileObject> objects{}; // Parents first, otherwise in the order of the file.
    std::map<MemberKey, std::vector<MemberEdit>> edits{};
    // Members that are objects of their own now, with everything below them, and those objects.
    std::map<MemberKey, base::ObjectId> extracted{};
    bool operator==(const SceneFile&) const;
};
std::vector<std::string> shownBy(const SceneFile&);  // The content its objects show, by key, each once.
std::optional<base::Error> validate(const SceneFile&);
std::uint64_t digest(const SceneFile&);
}
