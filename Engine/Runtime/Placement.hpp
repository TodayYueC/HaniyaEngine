#pragma once
// One scene in the world: the objects of its file, what they show, and for the scene the game starts with the maps that
// modules declare with defineScene. All of it goes one way: what code or a file says, then what a person changed, then an entity.
#include "Expander.hpp"
#include <functional>
#include <unordered_map>

namespace haniya::runtime {
class Placement {
public:
    // How it stands in the world. `copy` tells several of one scene apart, from the second on.
    struct Setting {
        std::optional<world::EntityHandle> root{};  // What its objects hang on.
        int copy = 1;
        bool maps = false;      // With the maps that no object of the scene shows.
        bool follows = false;   // `follow` may be called.
        bool defaults = false;  // With a camera and a light when it has none; one for 2D shows a window of this size.
        float width = 0, height = 0;
    };
    Placement(world::World&, render::Resources&, script::Host&, const std::optional<Scene>&, Setting, std::function<void(const std::string&)> warn);
    [[nodiscard]] Status place();
    // After modules were loaded anew or the scene is another one: changes what the code and the file
    // changed and leaves everything else, also what the game did since.
    [[nodiscard]] Status follow();
    // Destroys what still hangs where the scene put it, and places nothing any more. Tools can go on asking.
    [[nodiscard]] Status remove();
    [[nodiscard]] Status examine();  // Only looks everything up, for its errors and for edits().
    std::optional<world::EntityHandle> find(std::string_view object, std::string_view member) const;
    std::optional<world::EntityHandle> at(std::string_view path) const;  // "hall/lamp", and on into what the object shows.
    const std::vector<EditState>& edits() const noexcept { return notes_.edits; }
    [[nodiscard]] Result<FieldState> field(std::string_view object, std::string_view member, const std::string& name);
    [[nodiscard]] Result<PlacedThing> thing(std::string_view object) const;
    [[nodiscard]] Result<world::Transform> placeOf(std::string_view object, std::string_view member);
    [[nodiscard]] Result<std::vector<PlacedThing>> placed();
    [[nodiscard]] Result<Taken> take(std::string_view object, std::string_view member);

private:
    using Members = std::unordered_map<std::string, world::EntityHandle>;
    struct Shown : Expander::Shown {
        Parts parts;  // As placed.
        Members entities;
    };

    Shown& add(SceneObject, std::string location, std::int32_t order);
    void call(Shown&);  // By its names.
    [[nodiscard]] PlacedThing about(const Shown&) const;
    [[nodiscard]] Result<Parts> edited(const Shown& shown) { return expander_.edited(scene_ ? &*scene_ : nullptr, shown, notes_); }
    [[nodiscard]] Status placeAll(Shown&);
    [[nodiscard]] Status update(Shown&);
    [[nodiscard]] Status spawn(Shown&, const Parts&, std::size_t);
    [[nodiscard]] Status change(world::EntityHandle, const Part& before, const Part& now);
    // Components may hold other objects, so they wait until everything exists.
    void giveLater(Shown&, const Part* before, const Part& now);
    [[nodiscard]] Status give();
    [[nodiscard]] Status sceneObjects();
    [[nodiscard]] Status newMaps(bool started);  // Those that no object of the scene file shows.
    void unusedEdits();
    [[nodiscard]] Status addDefaults();
    void warn(const std::string& text) const { if (warn_) warn_(text); }

    world::World& world_;
    render::Resources& resources_;
    script::Host& host_;
    const std::optional<Scene>& scene_;
    const Setting setting_;
    bool gone_ = false;
    std::function<void(const std::string&)> warn_;
    Expander expander_;
    Expander::Notes notes_;
    std::vector<std::unique_ptr<Shown>> shown_;
    std::map<std::string, Shown*, std::less<>> names_;  // By id, name and the map it shows.
    std::map<std::string, Shown*, std::less<>> paths_;
    struct Gift {
        Shown* shown;
        std::string member, location;
        std::vector<content::SceneComponent> before, now;
    };
    std::vector<Gift> gifts_;
};
}
