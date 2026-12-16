#pragma once

#include <haniya/render/Components.hpp>
#include <filesystem>
#include <memory>

namespace haniya {
class Simulation;
struct PlayerOverlay;

// One HUD per v1 Presentation. Its world and resources must outlive the HUD.
class PlayerHud {
public:
    PlayerHud(render::Resources&, const std::filesystem::path& font);
    ~PlayerHud();
    void update(render::World&, render::EntityHandle camera, const Simulation&, PlayerOverlay);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
