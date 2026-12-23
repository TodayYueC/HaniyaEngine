#pragma once
// Everything that is in the world before the first step: objects of the scene file, the parts of the
// models they show, and maps that modules declare with defineScene. All of it goes one way: what code
// or a file says, then what a person changed, then an entity.
#include <haniya/runtime/Scene.hpp>
#include <haniya/script/Host.hpp>
#include <functional>
#include <unordered_map>

namespace haniya::runtime {
struct Part {
    std::string member;     // Empty for what stands for the whole object.
    std::string owner;      // The member whose edits count: the node, for a mesh hanging on it.
    std::int32_t parent = -1;
    bool moves = true;      // Edits move it; false for what only hangs on its owner.
    bool hidden = false;    // By itself.
    world::Transform local{};
    std::optional<render::MeshInstance> mesh{};
    std::vector<std::string> materials{};  // What it was told to wear instead of the mesh's own: one for all, or by slot.
    std::optional<render::Light> light{};
    std::optional<render::Lens> lens{};
    std::optional<render::Canvas> canvas{};
    std::vector<content::SceneComponent> components{};
    std::string location{};
};

using render::Status;

class Placement {
public:
    Placement(world::World&, render::Resources&, script::Host&, const ProjectManifest&, const std::optional<Scene>&, std::function<void(const std::string&)> warn);
    [[nodiscard]] Status place();
    // After modules were loaded anew or the scene is another one: changes what the code and the file
    // changed and leaves everything else, also what the game did since.
    [[nodiscard]] Status follow();
    std::optional<world::EntityHandle> find(std::string_view object, std::string_view member) const;
    const std::vector<EditState>& edits() const noexcept { return edits_; }
    [[nodiscard]] Result<FieldState> field(std::string_view object, std::string_view member, const std::string& name);
    [[nodiscard]] Result<PlacedThing> thing(std::string_view object) const;
    [[nodiscard]] Result<world::Transform> placeOf(std::string_view object, std::string_view member);
    [[nodiscard]] Result<std::vector<PlacedThing>> placed();
    [[nodiscard]] Result<Taken> take(std::string_view object, std::string_view member);

private:
    using Members = std::unordered_map<std::string, world::EntityHandle>;
    struct Shown {
        explicit Shown(SceneObject o) : object(std::move(o)) {}
        SceneObject object;
        std::string content, only, location;
        std::int32_t order = 0;   // Among the 2D objects.
        std::vector<Part> parts;  // As placed; only while modules can change.
        Members entities;
    };

    Shown& add(SceneObject, std::string content, std::string only, std::string location);
    [[nodiscard]] Result<std::vector<Part>> partsOf(const Shown&) const;  // As the code or the file has them.
    [[nodiscard]] Status addMap(std::vector<Part>&, const Shown&, const content::SceneAsset&) const;
    [[nodiscard]] Status addModel(std::vector<Part>&, std::int32_t under, const std::string& prefix, const script::Host::Model&, const render::MeshInstance& look,
                                  const std::vector<std::string>& materials, bool meters) const;
    [[nodiscard]] Status wear(render::MeshInstance&, const std::vector<std::string>& materials) const;
    [[nodiscard]] PlacedThing about(const Shown&) const;
    [[nodiscard]] Status edit(std::vector<Part>&, const Shown&);
    [[nodiscard]] Result<std::vector<Part>> edited(const Shown&);  // As it is meant to be before the game starts.
    static void hide(std::vector<Part>&);  // What is not visible, with everything below it.
    [[nodiscard]] Status apply(Part&, const Part& code, const MemberEdit&, EditState&) const;
    [[nodiscard]] Status placeAll(Shown&);
    [[nodiscard]] Status update(Shown&);
    [[nodiscard]] Status spawn(Shown&, const std::vector<Part>&, std::size_t);
    [[nodiscard]] Status change(world::EntityHandle, const Part& before, const Part& now);
    // Components may hold other objects, so they wait until everything exists.
    void giveLater(Shown&, const Part* before, const Part& now);
    [[nodiscard]] Status give();
    [[nodiscard]] Status sceneObjects();
    [[nodiscard]] Status newMaps(bool started);  // Those that no object of the scene file shows.
    void unusedEdits();
    [[nodiscard]] Status addDefaults();
    void warn(const std::string& text) const { if (warn_) warn_(text); }
    std::string sceneId() const;

    world::World& world_;
    render::Resources& resources_;
    script::Host& host_;
    const ProjectManifest& manifest_;
    const std::optional<Scene>& scene_;
    std::function<void(const std::string&)> warn_;
    std::vector<std::unique_ptr<Shown>> shown_;
    std::map<std::string, Shown*, std::less<>> names_;  // By id, name and the map it shows.
    struct Gift {
        Shown* shown;
        std::string member, location;
        std::vector<content::SceneComponent> before, now;
    };
    std::vector<Gift> gifts_;
    std::vector<EditState> edits_;
    std::set<MemberKey> used_;
};
}
