#pragma once
// The pose an entity is in. Meshes with a skin or other shapes follow the pose of the closest entity above them that has one,
// themselves included; a skin then stands where that entity does. Packages and games write poses, the engine draws them.
#include <haniya/render/Resources.hpp>
#include <memory>
#include <span>

namespace haniya::render {
struct PoseData {
    std::vector<base::Affine> joints;  // From each joint to the entity with the pose.
    std::vector<float> morphs;         // How much of each shape is there, by channel.
    bool operator==(const PoseData&) const = default;
};
struct Pose {
    std::shared_ptr<const PoseData> data;  // None: meshes are at rest.
};
// Marks what moves with one joint of the pose above it: a node of a model that hangs on its skeleton. Whoever writes the pose
// moves it as well.
struct Bone {
    std::int32_t joint = 0;
};
inline void hashValue(base::Hasher& h, const Bone& b) noexcept { h.i64(b.joint); }
inline void hashValue(base::Hasher& h, const Pose& p) noexcept {
    h.boolean(p.data != nullptr);
    if (!p.data) return;
    const auto floats = [&](base::Vec3 v) { h.f32(v.x).f32(v.y).f32(v.z); };
    h.u64(p.data->joints.size());
    for (const auto& j : p.data->joints) floats(j.axis[0]), floats(j.axis[1]), floats(j.axis[2]), floats(j.origin);
    h.u64(p.data->morphs.size());
    for (const float m : p.data->morphs) h.f32(m);
}

struct Posed {
    world::EntityHandle entity;  // That has the pose.
    std::shared_ptr<const PoseData> data;
    explicit operator bool() const noexcept { return data != nullptr; }
};
// The pose that a mesh of this entity follows.
Posed poseOf(const world::World&, world::EntityHandle, const MeshData&);
// Finite, and long enough for the mesh.
Status validate(const PoseData&);
Status fits(const PoseData&, const MeshData&);

// Everything between two poses of the same size; the second one otherwise.
std::shared_ptr<const PoseData> blend(const std::shared_ptr<const PoseData>& a, const std::shared_ptr<const PoseData>& b, float alpha);

// Where bent vertices are: as the entity with the pose sees them if the mesh has a skin that the pose moves, else as its own.
std::vector<base::Vec3> bent(const MeshData&, const PoseData&);
// Surely around one part of the mesh; the vertices can be moved by up to `margin` before they bend.
Bounds bentBounds(const MeshData&, const MeshMeasures&, std::size_t part, const PoseData&, base::Vec3 margin = {});
}  // namespace haniya::render
