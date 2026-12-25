#pragma once
// The scenes in the world: the one the game started with and those that scripts opened since, see ctx.scenes.
#include "Placement.hpp"

namespace haniya::runtime {
class OpenScenes {
public:
    OpenScenes(world::World&, render::Resources&, script::Host&, const ProjectManifest&, const std::optional<Scene>& start, std::function<void(const std::string&)> warn);
    [[nodiscard]] Status start();
    Placement& first() noexcept { return first_; }
    // Between steps: opens and closes what the last one asked for. A scene that cannot be placed leaves the others as they were.
    [[nodiscard]] Status settle();
    [[nodiscard]] Status follow();  // As Placement::follow, for all of them.
    // By name or id; "id#2" is that of the second scene of the same kind.
    std::optional<world::EntityHandle> find(std::string_view object, std::string_view member) const;
    std::optional<world::EntityHandle> at(std::uint64_t scene, std::string_view path) const;
    // What an object of a scene spawned with ctx.spawnModel consists of. Looked up once until something changes.
    [[nodiscard]] Result<std::shared_ptr<const std::vector<script::ScenePart>>> parts(const std::string& scene);
    // The changes by hand in one scene file, after its content was loaded; nothing of it is placed.
    [[nodiscard]] Result<std::vector<EditState>> examine(const std::string& scene);

private:
    struct Opened {
        std::uint64_t id;
        std::string name;
        int copy;
        std::optional<Scene> scene{};
        std::unique_ptr<Placement> placement{};
        world::EntityHandle root{};
    };
    [[nodiscard]] Result<world::EntityHandle> open(const script::Host::SceneWork&);
    [[nodiscard]] Status close(std::uint64_t);
    std::optional<Scene> read(const std::string& name) const;  // Nothing when there is no such scene any more.

    world::World& world_;
    render::Resources& resources_;
    script::Host& host_;
    const ProjectManifest& manifest_;
    const std::optional<Scene>& start_;
    std::function<void(const std::string&)> warn_;
    Placement first_;
    std::vector<std::unique_ptr<Opened>> opened_;
    Expander expander_;
    std::map<std::string, std::shared_ptr<const Parts>> parts_;
    std::size_t turn_ = 0;
};
}
