#include "RigView.hpp"
#include <cstring>

namespace haniya::extensions {
namespace {
using content::Track;
static_assert(sizeof(base::Affine) == 12 * sizeof(float) && sizeof(base::Vec3) == 3 * sizeof(float));
static_assert(HANIYA_TRACK_ROTATION == int(Track::Of::Rotation) && HANIYA_TRACK_MORPH == int(Track::Of::Morph) && HANIYA_BETWEEN_CUBIC == int(Track::Between::Cubic));

void require(bool ok, const std::string& where, const char* what) {
    if (!ok) throw Error{ErrorCode::InvalidValue, where, what};
}
template<class T> const float* floats(const std::vector<T>& from) { return from.empty() ? nullptr : reinterpret_cast<const float*>(from.data()); }
void copy(std::vector<base::Vec3>& to, const float* from, std::size_t count) {
    if (!from) return;
    to.resize(count);
    std::memcpy(to.data(), from, count * sizeof(base::Vec3));
}
}

HaniyaPose poseOf(const world::Transform& t) {
    return {{t.position.x, t.position.y, t.position.z}, {t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w}, {t.scale.x, t.scale.y, t.scale.z}};
}
world::Transform transformOf(const HaniyaPose& p) {
    return {{p.position[0], p.position[1], p.position[2]}, {p.rotation[0], p.rotation[1], p.rotation[2], p.rotation[3]}, {p.scale[0], p.scale[1], p.scale[2]}};
}

RigView::RigView(const content::ModelAsset& model) {
    const auto& rig = model.rig;
    raw_.struct_size = sizeof(raw_);
    std::memcpy(raw_.base, &rig.base, sizeof(raw_.base));
    for (const auto& j : rig.joints) joints_.push_back({j.name.c_str(), j.parent, poseOf(j.rest)});
    for (const auto& name : rig.morphs) morphs_.push_back(name.c_str());
    for (const auto& clip : model.clips) {
        auto& tracks = tracks_.emplace_back();
        for (const auto& t : clip.tracks)
            tracks.push_back({std::uint32_t(t.of), std::uint32_t(t.between), t.index, std::uint32_t(t.times.size()), t.times.data(), t.values.data()});
        clips_.push_back({clip.name.c_str(), clip.seconds, tracks.data(), std::uint32_t(tracks.size())});
    }
    raw_.joints = joints_.data(), raw_.joint_count = std::uint32_t(joints_.size());
    raw_.morphs = morphs_.data(), raw_.morph_rest = rig.morphRest.data(), raw_.morph_count = std::uint32_t(morphs_.size());
    raw_.clips = clips_.data(), raw_.clip_count = std::uint32_t(clips_.size());
}

BendView::BendView(const render::MeshData& m, HaniyaMeshDesc& d) {
    for (const auto& bind : m.skin.binds) {
        binds.push_back(bind.joint);
        const auto* from = reinterpret_cast<const float*>(&bind.inverse);
        inverse.insert(inverse.end(), from, from + 12);
    }
    skin = {m.skin.perVertex, m.skin.joints.data(), m.skin.weights.data(), std::uint32_t(binds.size()), binds.data(), inverse.data()};
    for (const auto& s : m.morphs)
        morphs.push_back({s.channel, s.first, std::uint32_t(s.positions.size()), floats(s.positions), floats(s.normals), floats(s.tangents)});
    if (!m.skin.empty()) d.skin = &skin;
    d.morphs = morphs.data(), d.morph_count = std::uint32_t(morphs.size());
}

void readRig(const HaniyaRig& d, content::ModelAsset& to) {
    auto& rig = to.rig;
    std::memcpy(&rig.base, d.base, sizeof(d.base));
    require(rig.base.inverse().has_value(), "rig/base", "joints without a parent would have no size; 1 0 0, 0 1 0, 0 0 1 and 0 0 0 change nothing");
    for (std::uint32_t i = 0; i < d.joint_count; ++i) {
        require(d.joints[i].name && *d.joints[i].name, "rig/joints/" + std::to_string(i), "a joint needs a name");
        rig.joints.push_back({d.joints[i].name, d.joints[i].parent, transformOf(d.joints[i].rest)});
    }
    for (std::uint32_t i = 0; i < d.morph_count; ++i) {
        require(d.morphs[i] && *d.morphs[i], "rig/morphs/" + std::to_string(i), "a shape needs a name");
        rig.morphs.emplace_back(d.morphs[i]);
        rig.morphRest.push_back(d.morph_rest ? d.morph_rest[i] : 0);
    }
    for (std::uint32_t c = 0; c < d.clip_count; ++c) {
        const auto& from = d.clips[c];
        const auto where = "rig/clips/" + std::to_string(c);
        require(from.name && *from.name, where, "a clip needs a name");
        auto& clip = to.clips.emplace_back();
        clip.name = from.name, clip.seconds = from.seconds;
        for (std::uint32_t t = 0; t < from.track_count; ++t) {
            const auto& track = from.tracks[t];
            require(track.of <= HANIYA_TRACK_MORPH && track.between <= HANIYA_BETWEEN_CUBIC && track.count && track.times && track.values, where + "/tracks/" + std::to_string(t), "a track needs a kind, times and values");
            auto& out = clip.tracks.emplace_back();
            out.of = Track::Of(track.of), out.between = Track::Between(track.between), out.index = track.index;
            out.times.assign(track.times, track.times + track.count);
            out.values.assign(track.values, track.values + track.count * out.width() * (out.between == Track::Between::Cubic ? 3 : 1));
        }
    }
    if (auto error = content::validate(rig)) throw *error;
}

void readBends(const HaniyaMeshDesc& d, render::MeshData& to) {
    if (d.skin) {
        const auto& s = *d.skin;
        require(s.per_vertex && s.joints && s.weights && s.bind_count && s.binds && s.inverse, "skin", "a skin needs joints, weights, binds and their inverse");
        const auto count = std::size_t(d.vertex_count) * s.per_vertex;
        to.skin.perVertex = s.per_vertex;
        to.skin.joints.assign(s.joints, s.joints + count);
        to.skin.weights.assign(s.weights, s.weights + count);
        for (std::uint32_t i = 0; i < s.bind_count; ++i) {
            auto& bind = to.skin.binds.emplace_back();
            bind.joint = s.binds[i];
            std::memcpy(&bind.inverse, s.inverse + i * 12, sizeof(bind.inverse));
        }
        for (const auto joint : to.skin.joints) require(joint < s.bind_count, "skin/joints", "names more joints than the skin has binds");
        for (const float w : to.skin.weights) require(w >= 0, "skin/weights", "a weight cannot be below 0");
        require(!content::tidy(to.skin), "skin/weights", "some vertices have no weight above 0; each has to follow a joint");
    }
    for (std::uint32_t i = 0; i < d.morph_count; ++i) {
        const auto& from = d.morphs[i];
        require(from.positions && from.first <= d.vertex_count && from.count <= d.vertex_count - from.first, "morphs/" + std::to_string(i), "a shape needs positions for vertices that the mesh has");
        render::MeshMorph out;
        out.channel = from.channel, out.first = from.first;
        copy(out.positions, from.positions, from.count);
        copy(out.normals, from.normals, from.count);
        copy(out.tangents, from.tangents, from.count);
        content::tidy(out, d.vertex_count);
        if (out.normals.empty()) content::morphNormals(to, out);
        to.morphs.push_back(std::move(out));
    }
}
}
