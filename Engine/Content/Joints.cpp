// What readers of files and code that makes skeletons share: joints from nodes, shapes of the same name, normals of shapes.
#include <haniya/content/Content.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace haniya::content {
void addJoints(ModelAsset& model, std::vector<bool> wanted, std::span<const world::Transform> rest) {
    for (auto i = model.nodes.size(); i-- > 0;)
        if (wanted[i] && model.nodes[i].parent >= 0) wanted[std::size_t(model.nodes[i].parent)] = true;
    for (std::size_t i = 0; i < model.nodes.size(); ++i) {
        if (!wanted[i]) continue;
        auto& node = model.nodes[i];
        node.joint = std::int32_t(model.rig.joints.size());
        model.rig.joints.push_back({node.name.empty() ? node.key : node.name, node.parent < 0 ? -1 : model.nodes[std::size_t(node.parent)].joint, rest[i]});
    }
}

void dropJointNodes(ModelAsset& model) {
    std::vector<bool> kept(model.nodes.size());
    for (auto i = model.nodes.size(); i-- > 0;) {
        const auto& n = model.nodes[i];
        kept[i] = kept[i] || n.joint < 0 || !n.meshes.empty() || n.object;
        if (kept[i] && n.parent >= 0) kept[std::size_t(n.parent)] = true;
    }
    std::vector<std::int32_t> place(model.nodes.size(), -1);
    std::vector<NodeAsset> out;
    for (std::size_t i = 0; i < model.nodes.size(); ++i) {
        if (!kept[i]) continue;
        place[i] = std::int32_t(out.size());
        auto& n = out.emplace_back(std::move(model.nodes[i]));
        if (n.parent >= 0) n.parent = place[std::size_t(n.parent)];
    }
    model.nodes = std::move(out);
}

RigPlace joinRig(ModelAsset& to, const ModelAsset& from, const base::Affine& place) {
    auto& rig = to.rig;
    RigPlace own{std::uint32_t(rig.joints.size()), {}};
    const auto around = *rig.base.inverse() * place * from.rig.base;
    for (auto joint : from.rig.joints) {
        if (joint.parent < 0) joint.rest = nearest(around * joint.rest.matrix());
        else joint.parent += std::int32_t(own.joints);
        rig.joints.push_back(std::move(joint));
    }
    for (std::size_t i = 0; i < from.rig.morphs.size(); ++i) {
        const auto& called = from.rig.morphs[i];
        auto name = called;
        for (int n = 2; std::find(rig.morphs.begin(), rig.morphs.end(), name) != rig.morphs.end(); ++n) name = called + "#" + std::to_string(n);
        own.morphs.push_back(std::uint32_t(rig.morphs.size()));
        rig.morphs.push_back(std::move(name)), rig.morphRest.push_back(from.rig.morphRest[i]);
    }
    for (const auto& clip : from.clips) {
        auto it = std::find_if(to.clips.begin(), to.clips.end(), [&](const Clip& c) { return c.name == clip.name; });
        if (it == to.clips.end()) it = to.clips.insert(it, {clip.name, 0, {}});
        it->seconds = std::max(it->seconds, clip.seconds);
        for (const auto& track : clip.tracks) {
            const bool shape = track.of == Track::Of::Morph;
            auto moved = !shape && from.rig.joints[track.index].parent < 0 ? placed(track, around) : track;
            moved.index = shape ? own.morphs[track.index] : own.joints + track.index;
            it->tracks.push_back(std::move(moved));
        }
    }
    return own;
}

void follow(render::MeshData& mesh, const Rig& rig, const RigPlace& to) {
    for (auto& bind : mesh.skin.binds) bind.joint += to.joints;
    for (auto& morph : mesh.morphs) morph.channel = to.morphs[morph.channel], morph.name = rig.morphs[morph.channel];
}

void joinShapes(ModelAsset& model, std::span<const std::string> owners) {
    auto& rig = model.rig;
    const auto track = [](const Clip& clip, std::size_t channel) -> const Track* {
        for (const auto& t : clip.tracks) if (t.of == Track::Of::Morph && t.index == channel) return &t;
        return nullptr;
    };
    const auto alike = [&](std::size_t a, std::size_t b) {
        if (rig.morphRest[a] != rig.morphRest[b]) return false;
        return std::all_of(model.clips.begin(), model.clips.end(), [&](const Clip& clip) {
            const auto *x = track(clip, a), *y = track(clip, b);
            return !x == !y && (!x || (x->between == y->between && x->times == y->times && x->values == y->values));
        });
    };
    std::vector<std::uint32_t> to(rig.morphs.size());
    std::vector<std::string> names;
    std::vector<float> rests;
    std::set<std::string> taken;
    std::map<std::string, std::vector<std::pair<std::size_t, std::uint32_t>>> kept;  // By name: from which channel, and its new place.
    for (std::size_t i = 0; i < rig.morphs.size(); ++i) {
        auto& same = kept[rig.morphs[i]];
        const auto it = std::find_if(same.begin(), same.end(), [&](const auto& other) { return alike(other.first, i); });
        if (it != same.end()) {
            to[i] = it->second;
            continue;
        }
        auto name = rig.morphs[i];
        if (!taken.insert(name).second) {
            name = owners[i] + "/" + rig.morphs[i];
            for (int n = 2; !taken.insert(name).second; ++n) name = owners[i] + "/" + rig.morphs[i] + "#" + std::to_string(n);
        }
        to[i] = std::uint32_t(names.size());
        same.emplace_back(i, to[i]);
        names.push_back(std::move(name)), rests.push_back(rig.morphRest[i]);
    }
    rig.morphs = std::move(names), rig.morphRest = std::move(rests);
    for (auto& mesh : model.meshes)
        for (auto& m : mesh.data.morphs) m.channel = to[m.channel], m.name = rig.morphs[m.channel];
    for (auto& clip : model.clips) {
        std::set<std::uint32_t> seen;
        std::erase_if(clip.tracks, [&](Track& t) {
            if (t.of != Track::Of::Morph) return false;
            t.index = to[t.index];
            return !seen.insert(t.index).second;
        });
    }
}

void morphNormals(const render::MeshData& mesh, render::MeshMorph& morph) {
    if (mesh.topology != render::Topology::Triangles || !mesh.layout.empty() || mesh.normals.empty() || morph.positions.empty()) return;
    const auto count = mesh.positions.size();
    // Vertices that texture coordinates or colours split still belong to one surface.
    struct Less {
        const render::MeshData& mesh;
        bool operator()(std::uint32_t a, std::uint32_t b) const {
            const int by = std::memcmp(&mesh.positions[a], &mesh.positions[b], sizeof(base::Vec3));
            return by ? by < 0 : std::memcmp(&mesh.normals[a], &mesh.normals[b], sizeof(base::Vec3)) < 0;
        }
    };
    std::map<std::uint32_t, std::uint32_t, Less> first(Less{mesh});
    std::vector<std::uint32_t> group(count);
    for (std::uint32_t i = 0; i < count; ++i) group[i] = first.try_emplace(i, i).first->second;
    const auto place = [&](std::uint32_t i) {
        const auto at = std::size_t(i) - morph.first;
        return i >= morph.first && at < morph.positions.size() ? mesh.positions[i] + morph.positions[at] : mesh.positions[i];
    };
    std::vector<base::Vec3> before(count), after(count);
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
        const auto old = base::cross(mesh.positions[b] - mesh.positions[a], mesh.positions[c] - mesh.positions[a]), now = base::cross(place(b) - place(a), place(c) - place(a));
        if (old == now) continue;
        for (const auto v : {a, b, c}) before[group[v]] = before[group[v]] + old, after[group[v]] = after[group[v]] + now;
    }
    // Faces that stay as they are count as well, but only where some other face moves.
    std::vector<bool> moves(count);
    for (std::size_t i = 0; i < count; ++i) moves[i] = before[i] != after[i];
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
        const auto old = base::cross(mesh.positions[b] - mesh.positions[a], mesh.positions[c] - mesh.positions[a]), now = base::cross(place(b) - place(a), place(c) - place(a));
        if (old == now) for (const auto v : {a, b, c}) if (moves[group[v]]) before[group[v]] = before[group[v]] + old, after[group[v]] = after[group[v]] + old;
    }
    std::vector<base::Vec3> all(count);
    std::size_t low = morph.first, high = morph.first + morph.positions.size();
    for (std::size_t i = 0; i < count; ++i) {
        const auto g = group[i];
        const float x = base::length(before[g]), y = base::length(after[g]);
        if (!moves[g] || !(x > 0) || !(y > 0)) continue;
        all[i] = after[g] * (1 / y) - before[g] * (1 / x);
        if (all[i] != base::Vec3{}) low = std::min(low, i), high = std::max(high, i + 1);
    }
    std::vector<base::Vec3> wide(high - low);
    std::copy(morph.positions.begin(), morph.positions.end(), wide.begin() + std::ptrdiff_t(morph.first - low));
    morph.positions = std::move(wide);
    morph.normals.assign(all.begin() + std::ptrdiff_t(low), all.begin() + std::ptrdiff_t(high));
    if (!morph.tangents.empty()) {
        std::vector<base::Vec3> tangents(high - low);
        std::copy(morph.tangents.begin(), morph.tangents.end(), tangents.begin() + std::ptrdiff_t(morph.first - low));
        morph.tangents = std::move(tangents);
    }
    morph.first = std::uint32_t(low);
}
}
