#pragma once

#include <haniya/render/Frame.hpp>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace haniya {
struct Scene;
class Simulation;
}

namespace haniya::v1 {
// One publishing stream per loaded scene. Recreate it after structural or asset edits.
// The simulation supplies world-space poses; neither constructor argument is borrowed.
class Presentation {
public:
    Presentation(const haniya::Scene&, const std::filesystem::path& sceneFile);
    ~Presentation();
    using Overlay = std::function<void(render::World&, render::EntityHandle camera)>;
    std::shared_ptr<const haniya::render::Frame> frame(const haniya::Simulation&, std::uint64_t number,
                                                       const Overlay& overlay = {});
    haniya::render::Resources& resources();
    // Empty for the camera, lights, or a foreign/stale handle.
    std::string entityId(haniya::render::EntityHandle) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
