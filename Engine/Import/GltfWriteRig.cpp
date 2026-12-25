#include "GltfWriteRig.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace haniya::importers {
using content::Clip;
using content::Track;

void RigWriter::place(Json& node, std::int32_t joint) const {
    const auto& j = model_.rig.joints[std::size_t(joint)];
    const auto t = j.parent < 0 && model_.rig.base != base::Affine{} ? content::nearest(model_.rig.base * j.rest.matrix()) : j.rest;
    node.erase("matrix");
    if (t.position != base::Vec3{}) node["translation"] = {t.position.x, t.position.y, t.position.z};
    if (t.rotation != base::Quat{}) node["rotation"] = {t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w};
    if (t.scale != base::Vec3{1, 1, 1}) node["scale"] = {t.scale.x, t.scale.y, t.scale.z};
}

void RigWriter::joints(std::vector<Json>& nodes, Json& roots) {
    const auto& all = model_.rig.joints;
    nodeOf_.assign(all.size(), SIZE_MAX);
    for (std::size_t i = 0; i < model_.nodes.size(); ++i)
        if (model_.nodes[i].joint >= 0) nodeOf_[std::size_t(model_.nodes[i].joint)] = i;
    for (std::size_t j = 0; j < all.size(); ++j) {
        if (nodeOf_[j] != SIZE_MAX) continue;
        Json node = Json::object();
        if (!all[j].name.empty()) node["name"] = all[j].name;
        place(node, std::int32_t(j));
        nodeOf_[j] = nodes.size();
        if (all[j].parent < 0) roots.push_back(nodes.size());
        else nodes[nodeOf_[std::size_t(all[j].parent)]]["children"].push_back(nodes.size());
        nodes.push_back(std::move(node));
    }
    if (skins_.empty()) return;
    auto& skins = doc_["skins"];
    for (const auto& skin : skins_) {
        Json out{{"joints", Json::array()}};
        std::vector<float> inverse;
        for (const auto& bind : skin) {
            out["joints"].push_back(nodeOf_[bind.joint]);
            for (const auto& a : bind.inverse.axis) inverse.insert(inverse.end(), {a.x, a.y, a.z, 0});
            const auto& o = bind.inverse.origin;
            inverse.insert(inverse.end(), {o.x, o.y, o.z, 1});
        }
        out["inverseBindMatrices"] = accessor_(inverse.data(), inverse.size() * 4, 5126, skin.size(), "MAT4");
        skins.push_back(std::move(out));
    }
}

const std::vector<render::MeshSkin::Bind>& RigWriter::binds(const std::vector<std::uint32_t>& list) {
    const auto [it, added] = binds_.try_emplace(list);
    if (added) {
        for (const auto part : list)
            for (const auto& bind : model_.meshes[part].data.skin.binds)
                if (std::find(it->second.begin(), it->second.end(), bind) == it->second.end()) it->second.push_back(bind);
        std::stable_sort(it->second.begin(), it->second.end(), [](const auto& a, const auto& b) { return a.joint < b.joint; });
    }
    return it->second;
}

std::optional<std::size_t> RigWriter::skinOf(const std::vector<std::uint32_t>& list) {
    const auto& own = binds(list);
    if (own.empty()) return {};
    const auto it = std::find(skins_.begin(), skins_.end(), own);
    if (it != skins_.end()) return std::size_t(it - skins_.begin());
    skins_.push_back(own);
    return skins_.size() - 1;
}

std::vector<std::uint32_t> RigWriter::channels(const std::vector<std::uint32_t>& list) const {
    std::vector<std::uint32_t> out;
    for (const auto part : list)
        for (const auto& m : model_.meshes[part].data.morphs)
            if (std::find(out.begin(), out.end(), m.channel) == out.end()) out.push_back(m.channel);
    std::sort(out.begin(), out.end());
    return out;
}

// Only the vertices that move, where others do not.
std::size_t RigWriter::vectors(const std::vector<base::Vec3>& v, std::size_t first, std::size_t count, bool box) {
    std::size_t at = 0;
    if (v.size() == count) at = accessor_(v.data(), v.size() * 12, 5126, count, "VEC3");
    else {
        at = doc_["accessors"].size();
        doc_["accessors"].push_back({{"componentType", 5126}, {"count", count}, {"type", "VEC3"}});
        if (!v.empty()) {
            std::vector<std::uint32_t> index(v.size());
            for (std::size_t i = 0; i < v.size(); ++i) index[i] = std::uint32_t(first + i);
            // Accessors of their own would not be allowed; only the views they made are used.
            const auto where = accessor_(index.data(), index.size() * 4, 5125, index.size(), "SCALAR"), values = accessor_(v.data(), v.size() * 12, 5126, v.size(), "VEC3");
            auto& all = doc_["accessors"];
            all[at]["sparse"] = {{"count", v.size()}, {"indices", {{"bufferView", all[where]["bufferView"]}, {"componentType", 5125}}}, {"values", {{"bufferView", all[values]["bufferView"]}}}};
            all.erase(all.size() - 1), all.erase(all.size() - 1);
        }
    }
    if (box) {
        base::Vec3 low = v.size() == count && count ? v[0] : base::Vec3{}, high = low;
        for (const auto& p : v)
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)}, high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        doc_["accessors"][at]["min"] = {low.x, low.y, low.z}, doc_["accessors"][at]["max"] = {high.x, high.y, high.z};
    }
    return at;
}

void RigWriter::bend(const std::vector<std::uint32_t>& list, Json& mesh, const std::vector<std::size_t>& partOf) {
    const auto& all = binds(list);
    const auto shapes = channels(list);
    std::size_t sets = 0;
    for (const auto part : list) sets = std::max<std::size_t>(sets, (model_.meshes[part].data.skin.perVertex + 3) / 4);
    for (std::size_t p = 0; p < list.size() && (sets || !shapes.empty()); ++p) {
        const auto& data = model_.meshes[list[p]].data;
        const auto count = std::size_t(render::vertexCount(data));
        Json attributes = Json::object(), targets = Json::array();
        const auto& skin = data.skin;
        std::vector<std::uint16_t> to;
        for (const auto& bind : skin.binds) to.push_back(std::uint16_t(std::find(all.begin(), all.end(), bind) - all.begin()));
        for (std::size_t set = 0; set < sets && !skin.empty(); ++set) {
            std::vector<std::uint16_t> joints(count * 4);
            std::vector<float> weights(count * 4);
            for (std::size_t v = 0; v < count; ++v)
                for (std::size_t i = 0; i < 4 && set * 4 + i < skin.perVertex; ++i) {
                    const auto from = v * skin.perVertex + set * 4 + i;
                    weights[v * 4 + i] = skin.weights[from];
                    joints[v * 4 + i] = skin.weights[from] > 0 ? to[skin.joints[from]] : std::uint16_t(0);  // As the format asks for.
                }
            attributes["JOINTS_" + std::to_string(set)] = accessor_(joints.data(), joints.size() * 2, 5123, count, "VEC4");
            attributes["WEIGHTS_" + std::to_string(set)] = accessor_(weights.data(), weights.size() * 4, 5126, count, "VEC4");
        }
        for (const auto channel : shapes) {
            const auto m = std::find_if(data.morphs.begin(), data.morphs.end(), [&](const render::MeshMorph& each) { return each.channel == channel; });
            Json target;
            const bool has = m != data.morphs.end();
            target["POSITION"] = vectors(has ? m->positions : std::vector<base::Vec3>{}, has ? m->first : 0, count, true);
            if (has && !m->normals.empty()) target["NORMAL"] = vectors(m->normals, m->first, count, false);
            if (has && !m->tangents.empty()) target["TANGENT"] = vectors(m->tangents, m->first, count, false);
            targets.push_back(std::move(target));
        }
        auto& primitives = mesh["primitives"];
        for (std::size_t i = 0; i < partOf.size(); ++i) {
            if (partOf[i] != p) continue;
            primitives[i]["attributes"].update(attributes);
            if (!targets.empty()) primitives[i]["targets"] = targets;
        }
    }
    if (shapes.empty()) return;
    for (const auto channel : shapes) {
        mesh["weights"].push_back(model_.rig.morphRest[channel]);
        mesh["extras"]["targetNames"].push_back(model_.rig.morphs[channel]);
    }
}

void RigWriter::shows(std::size_t at, const std::vector<std::uint32_t>& list) {
    if (auto own = channels(list); !own.empty()) shaped_.emplace_back(at, std::move(own));
}

void RigWriter::weights(const Clip& clip, Json& out) {
    for (const auto& [node, own] : shaped_) {
        std::vector<const Track*> tracks(own.size());
        const Track* first = nullptr;
        bool alike = true;
        for (std::size_t i = 0; i < own.size(); ++i)
            for (const auto& t : clip.tracks) {
                if (t.of != Track::Of::Morph || t.index != own[i]) continue;
                tracks[i] = &t;
                if (!first) first = &t;
                alike &= t.between == first->between && t.times == first->times;
            }
        if (!first) continue;
        // One list of times for all shapes of a mesh: that of each when they agree, else all of them.
        std::vector<float> times = first->times, values;
        const bool cubic = alike && first->between == Track::Between::Cubic;
        if (!alike) {
            for (const auto* t : tracks) if (t) times.insert(times.end(), t->times.begin(), t->times.end());
            for (int i = 1; float(i) / 30 < clip.seconds; ++i)
                if (std::any_of(tracks.begin(), tracks.end(), [](const Track* t) { return t && t->between != Track::Between::Linear; })) times.push_back(float(i) / 30);
            std::sort(times.begin(), times.end());
            times.erase(std::unique(times.begin(), times.end()), times.end());
        }
        for (std::size_t k = 0; k < times.size(); ++k)
            for (std::size_t part = 0; part < (cubic ? 3u : 1u); ++part)
                for (std::size_t i = 0; i < own.size(); ++i) {
                    if (!tracks[i]) values.push_back(cubic && part != 1 ? 0 : model_.rig.morphRest[own[i]]);
                    else if (alike) values.push_back(tracks[i]->values[cubic ? k * 3 + part : k]);
                    else {
                        float v = 0;
                        content::sample(*tracks[i], times[k], &v);
                        values.push_back(v);
                    }
                }
        const auto input = accessor_(times.data(), times.size() * 4, 5126, times.size(), "SCALAR"), output = accessor_(values.data(), values.size() * 4, 5126, values.size(), "SCALAR");
        doc_["accessors"][input]["min"] = Json::array({times.front()}), doc_["accessors"][input]["max"] = Json::array({times.back()});
        out["channels"].push_back({{"sampler", out["samplers"].size()}, {"target", {{"node", node}, {"path", "weights"}}}});
        out["samplers"].push_back({{"input", input}, {"output", output}, {"interpolation", cubic ? "CUBICSPLINE" : alike && first->between == Track::Between::Step ? "STEP" : "LINEAR"}});
    }
}

void RigWriter::animations() {
    constexpr const char *paths[]{"translation", "rotation", "scale"}, *ways[]{"LINEAR", "STEP", "CUBICSPLINE"};
    std::map<std::vector<float>, std::size_t> inputs;
    for (const auto& clip : model_.clips) {
        Json out{{"channels", Json::array()}, {"samplers", Json::array()}};
        if (!clip.name.empty()) out["name"] = clip.name;
        for (const auto& track : clip.tracks) {
            if (track.of == Track::Of::Morph) continue;
            // Joints without a parent hang on nothing in the file, so what the model adds to them goes into their animation.
            const auto t = model_.rig.joints[track.index].parent < 0 ? content::placed(track, model_.rig.base) : track;
            const auto [input, added] = inputs.try_emplace(t.times);
            if (added) {
                input->second = accessor_(t.times.data(), t.times.size() * 4, 5126, t.times.size(), "SCALAR");
                doc_["accessors"][input->second]["min"] = Json::array({t.times.front()}), doc_["accessors"][input->second]["max"] = Json::array({t.times.back()});
            }
            const auto output = accessor_(t.values.data(), t.values.size() * 4, 5126, t.values.size() / t.width(), t.of == Track::Of::Rotation ? "VEC4" : "VEC3");
            out["channels"].push_back({{"sampler", out["samplers"].size()}, {"target", {{"node", nodeOf_[t.index]}, {"path", paths[std::size_t(t.of)]}}}});
            out["samplers"].push_back({{"input", input->second}, {"output", output}, {"interpolation", ways[std::size_t(t.between)]}});
        }
        weights(clip, out);
        // The last key can come before the end, which only the engine knows about.
        out["extras"] = {{"haniya", {{"seconds", clip.seconds}}}};
        if (!out["channels"].empty()) doc_["animations"].push_back(std::move(out));
    }
}
}
