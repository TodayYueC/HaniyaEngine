#pragma once
// What an object of a scene has besides its place and what it shows. Scenes of modules and nodes of
// models share it, so an object can be taken out of one and into the other.
#include <haniya/render/Components.hpp>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace haniya::content {
// Another object of the same scene or model, for fields that hold an entity. An empty key is no entity.
struct SceneMember {
    std::string key;
    bool operator==(const SceneMember&) const = default;
};
using SceneValue = std::variant<bool, double, std::string, std::vector<double>, SceneMember>;
// A component that modules declare with defineComponent; fields left out have their defaults.
struct SceneComponent {
    std::string name;
    std::map<std::string, SceneValue> fields;
    bool operator==(const SceneComponent&) const = default;
};

struct ObjectData {
    render::Color tint{};
    std::array<float, 4> params{};
    std::uint32_t layers = 1;
    bool castShadows = true, pickable = true, visible = true;
    std::optional<render::Light> light{};
    std::optional<render::Lens> lens{};
    std::optional<render::Canvas> canvas{};
    std::vector<SceneComponent> components{};

    bool operator==(const ObjectData&) const noexcept;
};
bool same(const std::optional<render::Light>&, const std::optional<render::Light>&) noexcept;
bool same(const std::optional<render::Lens>&, const std::optional<render::Lens>&) noexcept;
bool same(const std::optional<render::Canvas>&, const std::optional<render::Canvas>&) noexcept;
std::optional<base::Error> validate(const ObjectData&);  // Without what its components refer to.
}
