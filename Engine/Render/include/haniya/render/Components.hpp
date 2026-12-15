#pragma once
// World components that describe what to draw and how to light and view it. Orientation comes
// from core.Transform: lights and lenses look along local -Z with +Y up.
#include <haniya/render/Resources.hpp>
#include <array>

namespace haniya::render {
using world::EntityHandle;
using world::World;

// Draws a mesh. materials[slot] supplies the material for each submesh slot.
struct MeshInstance {
    MeshHandle mesh;
    std::array<MaterialHandle, maxSlots> materials{};
    Color tint;                  // Multiplies the material base color; the only per-instance difference.
    std::uint32_t layers = 1;    // Bit mask matched against Lens::layers.
    bool castShadows = true;
    bool pickable = true;
};

enum class LightKind { Directional, Point, Spot };
struct Light {
    LightKind kind = LightKind::Directional;
    Vec3 color{1, 1, 1};  // Linear.
    float intensity = 1;
    float range = 10;          // Point and spot only.
    float inner = .3f, outer = .5f;  // Spot half-angles in radians.
    bool castShadows = false;
};

struct Lens {
    bool orthographic = false;
    float fovY = 1.0471976f;  // Perspective vertical field of view in radians.
    float height = 10;        // Orthographic view height in world units.
    float nearPlane = .1f, farPlane = 1000;
    std::uint32_t layers = ~0u;
};

// Registers core.MeshInstance, core.Light and core.Lens.
Status install(World& world);
Status validate(const Light& light);
Status validate(const Lens& lens);
// Mesh and every material used by the mesh's submeshes must be live.
Status validate(const MeshInstance& instance, const Resources& resources);
std::string_view kindName(LightKind kind) noexcept;
}
