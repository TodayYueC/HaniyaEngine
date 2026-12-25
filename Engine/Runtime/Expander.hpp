#pragma once
// What an object of a scene shows, as the entities it becomes: a model, a map of defineScene or another scene, whose objects
// show something in turn. First what code or a file says, then what people changed in each scene on the way out.
#include <haniya/runtime/Scene.hpp>
#include <haniya/script/Host.hpp>
#include <haniya/script/ModelParts.hpp>
#include <functional>

namespace haniya::runtime {
using render::Status;
using Part = script::ScenePart;
using Parts = std::vector<Part>;

// Names of the objects of a scene file behind those of their parents, as defineScene gives them: "hall/lamp", "hall/lamp#2".
std::vector<std::string> objectPaths(const Scene&);

class Expander {
public:
    struct Shown {
        SceneObject object;
        std::string location;
        std::int32_t order = 0;  // Among the 2D objects.
    };
    // What came of the changes in one scene.
    struct Notes {
        std::vector<EditState> edits;
        std::set<MemberKey> used;
    };
    Expander(const script::Host& host, std::function<void(const std::string&)> warn) : host_(host), warn_(std::move(warn)) {}

    [[nodiscard]] Result<Parts> code(const Shown&);  // As the code or the files have it.
    // With the changes by hand of the scene the object is in.
    [[nodiscard]] Result<Parts> edited(const Scene*, const Shown&, Notes&);
    [[nodiscard]] Result<Parts> whole(const std::string& scene);  // Everything a scene shows, below one part without a name.
    static void hide(Parts&);          // What is not visible, with everything below it.
    static std::int32_t orderAfter(const Parts&, std::int32_t order);
    void warn(const std::string& text) { if (told_.insert(text).second && warn_) warn_(text); }  // Once.
    void forget() { told_.clear(); }

private:
    struct Look {
        const render::MeshInstance& mesh;
        const std::vector<std::string>& materials;
    };
    [[nodiscard]] Status addMap(Parts&, const Shown&, const content::SceneAsset&);
    [[nodiscard]] Status addFile(Parts&, std::int32_t under, const std::string& prefix, const Scene&, const Look&, std::int32_t order);
    [[nodiscard]] Status addModel(Parts&, std::int32_t under, const std::string& prefix, const script::Host::Model&, const Look&, bool meters) const;
    [[nodiscard]] Status addNested(Parts&, std::int32_t under, const std::string& prefix, const std::string& scene, const Look&, const std::string& location, std::int32_t order);
    [[nodiscard]] Status dress(Part&, const Look&) const;
    [[nodiscard]] Status wear(render::MeshInstance&, const std::vector<std::string>& materials) const;
    [[nodiscard]] Status edit(Parts&, const Scene&, const Shown&, Notes&);
    [[nodiscard]] Status apply(Part&, const Part& code, const MemberEdit&, EditState&) const;

    const script::Host& host_;
    std::function<void(const std::string&)> warn_;
    std::set<std::string> told_;
};
}
