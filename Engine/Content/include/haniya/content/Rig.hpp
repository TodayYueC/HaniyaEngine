#pragma once
// The skeleton of a model and what moves it over time. Joints are not nodes: they cost nothing until something poses them.
// Playing clips is the business of packages and games.
#include <haniya/render/Pose.hpp>
#include <haniya/world/World.hpp>

namespace haniya::content {
struct Joint {
    bool operator==(const Joint&) const = default;
    std::string name;
    std::int32_t parent = -1;  // An earlier joint.
    world::Transform rest;     // Relative to the parent.
};

struct Rig {
    bool operator==(const Rig&) const = default;
    base::Affine base;  // From what joints without a parent stand in to the model.
    std::vector<Joint> joints;
    std::vector<std::string> morphs;  // Names of the channels of PoseData::morphs.
    std::vector<float> morphRest;     // As many.
    bool empty() const noexcept { return joints.empty() && morphs.empty(); }
};

struct Track {
    bool operator==(const Track&) const = default;
    enum class Of : std::uint8_t { Position, Rotation, Scale, Morph };
    enum class Between : std::uint8_t { Linear, Step, Cubic };
    Of of = Of::Position;
    Between between = Between::Linear;
    std::uint32_t index = 0;     // Of the joint, or of the shape.
    std::vector<float> times;    // Seconds, growing.
    std::vector<float> values;   // 3, 4 (x, y, z, w), 3 or 1 for each time; for Cubic the incoming slope, the value and the outgoing slope.
    std::size_t width() const noexcept { return of == Of::Rotation ? 4 : of == Of::Morph ? 1 : 3; }
};

// The value at a moment, as `width()` numbers; before the first key and after the last one it stays.
void sample(const Track&, float time, float* out);

// The track of a joint whose surroundings are moved.
Track placed(const Track&, const base::Affine&);

struct Clip {
    bool operator==(const Clip&) const = default;
    std::string name;
    float seconds = 0;
    std::vector<Track> tracks;  // One for each joint and property at most; the others are at rest.
};

// Transforms have rotation, scale and position. Of a matrix that is sheared the closest one, as only parents of uneven scale make it.
world::Transform nearest(const base::Affine&);
base::Quat unit(base::Quat);  // No rotation for one without a length.
// Makes the weights of every vertex add up to 1, and drops places that none needs and joints that move nothing;
// the others are in the order of the rig. Returns how many had no weight at all, which
// now follow the first joint.
std::size_t tidy(render::MeshSkin&);
// Keeps the vertices from the first to the last that move. Lists that say nothing are dropped.
void tidy(render::MeshMorph&, std::size_t vertices);
// Moves the vertices as well as normals, tangents and shapes; mirrored triangles are turned around. The joints stay where they are.
void moveMesh(render::MeshData&, const base::Affine&);
// Adds what bends the vertices of `from`, which come after `before` others. Joints keep their numbers.
render::Status joinBends(render::MeshData& to, std::size_t before, const render::MeshData& from);

struct ModelAsset;
render::Status validate(const Rig&);
render::Status validate(const Clip&, const Rig&);
render::PoseData restPose(const Rig&);
std::vector<base::Affine> restJoints(const Rig&);  // In the model.

// Files say where vertices are for each joint, not how they look before anything poses them. This changes meshes with a skin so
// that they stand at rest where their node is, which any pose undoes again. Comes before normalize.
void settleSkins(ModelAsset&);
// Makes joints of the nodes that something moves, and of those they hang on. `rest` has a place for every node.
void addJoints(ModelAsset&, std::vector<bool> wanted, std::span<const world::Transform> rest);
// Shapes of the same name become one if they move alike in everything; the others get the name of what they belong to in front.
// `owners` has a name for every shape.
void joinShapes(ModelAsset&, std::span<const std::string> owners);
// Takes the nodes away that are joints and nothing else: what does not draw, carries no object and has nothing of that kind below it.
// The rig still has them. Comes after settleSkins.
void dropJointNodes(ModelAsset&);
// Adds the skeleton, shapes and clips of `from`, which stands at `place` in `to`. Clips of the same name become one. Returns where
// they are now, for the meshes that come along.
struct RigPlace {
    std::uint32_t joints = 0;           // The first of the joints.
    std::vector<std::uint32_t> morphs;  // Where each shape is.
};
RigPlace joinRig(ModelAsset& to, const ModelAsset& from, const base::Affine& place);
void follow(render::MeshData&, const Rig&, const RigPlace&);
// How the normals change with the places, for a shape that says nothing about them.
void morphNormals(const render::MeshData&, render::MeshMorph&);
}
