#pragma once
// World components that describe what to draw and how to light and view it. Orientation comes
// from core.Transform: lights and lenses look along local -Z with +Y up.
#include <haniya/render/MaterialSlots.hpp>
#include <haniya/render/Resources.hpp>
#include <array>
#include <optional>

namespace haniya::render {
using world::EntityHandle;
using world::World;

// Draws a mesh. materials[slot] supplies the material for each submesh slot.
struct MeshInstance {
    MeshHandle mesh;
    MaterialSlots materials;
    Color tint;                  // Multiplies the material base color; the only per-instance difference.
    std::uint32_t layers = 1;    // Bit mask matched against Lens::layers.
    bool castShadows = true;
    bool pickable = true;
    std::array<float, 4> params{};  // Per-instance shader input instanceParams.
};

// Puts an instance on the 2D canvas: drawn after 3D without depth, ordered by layer, then order,
// then entity slot. Picking prefers the topmost canvas item. A pure 2D game uses only these.
struct Canvas {
    std::int32_t layer = 0, order = 0;
    // Optional normalized viewport scissor rectangle [x, y, width, height], top-left origin.
    bool clip = false;
    std::array<float, 4> scissor{0, 0, 1, 1};
};

enum class LightKind { Directional, Point, Spot };
struct Light {
    LightKind kind = LightKind::Directional;
    Vec3 color{1, 1, 1};  // Linear.
    float intensity = 1;
    float range = 10;          // Point and spot only.
    float inner = .3f, outer = .5f;  // Spot half-angles in radians.
    bool castShadows = false;
    // Point and spot: fades with the square of the distance, as in nature. The intensity is what arrives one meter away, and
    // the last part before the range fades to nothing. Otherwise it is full at the lamp and fades evenly up to its range.
    bool natural = false;
    std::uint32_t layers = ~0u;  // Lights the instances that share one of these, whose shadows it casts.
    // How large the lamp is, which softens its shadows with the distance from what casts them: of a point or spot light in
    // meters, of a directional one half the angle in radians that it takes up in the sky (0.0047 for the sun). 0 keeps edges sharp.
    float radius = 0;
};

struct Lens {
    bool orthographic = false;
    float fovY = 1.0471976f;  // Perspective vertical field of view in radians.
    float height = 10;        // Orthographic view height in world units.
    float nearPlane = .1f, farPlane = 1000;
    std::uint32_t layers = ~0u;
    // Normalized rectangle of the target, top-left origin: x, y, width, height. Views draw by
    // order, then entity slot, so several cameras can share one target.
    std::array<float, 4> viewport{0, 0, 1, 1};
    std::int32_t order = 0;
    // Instead of fovY, height and the target's width to height: the matrix from view to clip space, column after column, for
    // frusta to one side, tilted near planes and the like. nearPlane and farPlane still say which distances it covers.
    std::optional<std::array<float, 16>> projection;
};

// Registers core.MeshInstance, core.Light, core.Lens and core.Canvas.
// State digests (R09). Resource handles hash slot and generation.
inline void hashValue(base::Hasher& h, Color c) noexcept { h.f32(c.r).f32(c.g).f32(c.b).f32(c.a); }
inline void hashFour(base::Hasher& h, const std::array<float, 4>& v) noexcept {
    for (const float x : v) h.f32(x);
}
inline void hashValue(base::Hasher& h, const MeshInstance& m) noexcept {
    h.u64(m.mesh.slot).u64(m.mesh.generation);
    // At least eight slots, so digests recorded before slots became unlimited still match.
    for (std::size_t i = 0, n = std::max<std::size_t>(m.materials.size(), 8); i < n; ++i) {
        const auto material = m.materials[i];
        h.u64(material.slot).u64(material.generation);
    }
    hashValue(h, m.tint);
    h.u64(m.layers).boolean(m.castShadows).boolean(m.pickable);
    hashFour(h, m.params);
}
inline void hashValue(base::Hasher& h, const Canvas& c) noexcept {
    h.i64(c.layer).i64(c.order).boolean(c.clip);
    if (c.clip) hashFour(h, c.scissor);
}
inline void hashValue(base::Hasher& h, const Light& l) noexcept {
    h.u64(std::uint64_t(l.kind));
    hashValue(h, l.color);
    h.f32(l.intensity).f32(l.range).f32(l.inner).f32(l.outer).boolean(l.castShadows);
    if (l.natural) h.text("natural");
    if (l.radius) h.text("radius").f32(l.radius);
    if (l.layers != ~0u) h.u64(l.layers);
}
inline void hashValue(base::Hasher& h, const Lens& l) noexcept {
    h.boolean(l.orthographic).f32(l.fovY).f32(l.height).f32(l.nearPlane).f32(l.farPlane).u64(l.layers);
    hashFour(h, l.viewport);
    h.i64(l.order);
    // Only when it is set, so that older digests still match.
    if (l.projection)
        for (const float x : *l.projection) h.f32(x);
}

Status install(World& world);
Status validate(const Light& light);
Status validate(const Lens& lens);
// Mesh and every material used by the mesh's submeshes must be live.
Status validate(const MeshInstance& instance, const Resources& resources);
std::string_view kindName(LightKind kind) noexcept;
}
