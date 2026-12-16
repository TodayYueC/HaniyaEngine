#pragma once
#include "RenderTrial.hpp"
#include <haniya/text/Labels.hpp>
#include <filesystem>

namespace trial {
enum class TourMode { None, Edit, Replay };

// The procedural scene owns every handle. Save only the edit and the selected
// object's local identity, then resolve it against a fresh deterministic build.
struct Tour {
    Backend& backend;
    r::World& world;
    r::Resources& resources;
    haniya::text::Labels* labels;
    r::EntityHandle sunlight;
    r::MaterialHandle windows;

    void save(const std::filesystem::path& folder, std::uint64_t number);
    void reopen(const std::filesystem::path& folder);
private:
    void change(r::EntityHandle target, const std::string& text);
};
}
