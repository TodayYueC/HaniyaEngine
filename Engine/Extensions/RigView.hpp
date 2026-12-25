#pragma once
// Skeletons, shapes and clips on their way to an extension and back.
#include "Internal.hpp"
#include <haniya/content/Content.hpp>

namespace haniya::extensions {
// Points into the model, which must outlive this.
class RigView {
public:
    explicit RigView(const content::ModelAsset&);
    RigView(const RigView&) = delete;
    RigView& operator=(const RigView&) = delete;
    const HaniyaRig& get() const noexcept { return raw_; }

private:
    HaniyaRig raw_{};
    std::vector<HaniyaJoint> joints_;
    std::vector<const char*> morphs_;
    std::vector<std::vector<HaniyaTrack>> tracks_;
    std::vector<HaniyaClip> clips_;
};

// What bends one mesh, for its description.
struct BendView {
    HaniyaSkin skin{};
    std::vector<std::uint32_t> binds;
    std::vector<float> inverse;
    std::vector<HaniyaMorph> morphs;
    BendView(const render::MeshData&, HaniyaMeshDesc&);
    BendView(const BendView&) = delete;
    BendView& operator=(const BendView&) = delete;
};

// The other way; both throw base::Error.
void readRig(const HaniyaRig&, content::ModelAsset& to);
void readBends(const HaniyaMeshDesc&, render::MeshData& to);

HaniyaPose poseOf(const world::Transform&);
world::Transform transformOf(const HaniyaPose&);
}
