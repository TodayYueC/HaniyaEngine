// Skins, other shapes and animations of glTF.
#include "GltfRig.hpp"
#include <algorithm>
#include <cmath>

namespace haniya::importers {
namespace {
using content::Clip;
using content::Track;

std::vector<base::Vec3> vectors(const std::vector<float>& v) {
    std::vector<base::Vec3> out(v.size() / 3);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = {v[i * 3], v[i * 3 + 1], v[i * 3 + 2]};
    return out;
}

struct Builder {
    const GltfData& data;
    const GltfPlaces& places;
    const Spend& spend;
    std::vector<Loss>& losses;
    ModelAsset& model;
    std::vector<std::int32_t> jointOf;  // By node of the file.

    std::size_t indexOf(const cgltf_node* n) const { return std::size_t(n - data->nodes); }

    void joints() {
        std::vector<bool> wanted(model.nodes.size());
        const auto want = [&](const cgltf_node* n) {
            if (const auto at = places.nodes[indexOf(n)]; at >= 0) wanted[std::size_t(at)] = true;
        };
        for (const auto& n : std::span(data->nodes, data->nodes_count))
            if (n.skin && places.nodes[indexOf(&n)] >= 0)
                for (const auto* joint : std::span(n.skin->joints, n.skin->joints_count)) want(joint);
        for (const auto& a : std::span(data->animations, data->animations_count))
            for (const auto& c : std::span(a.channels, a.channels_count))
                if (c.target_node && c.target_path != cgltf_animation_path_type_weights) want(c.target_node);
        std::vector<world::Transform> rest(model.nodes.size());
        for (std::size_t i = 0; i < data->nodes_count; ++i) {
            const auto& n = data->nodes[i];
            if (places.nodes[i] < 0) continue;
            const auto& node = model.nodes[std::size_t(places.nodes[i])];
            auto& t = rest[std::size_t(places.nodes[i])];
            if (n.has_matrix) {
                t = content::nearest(node.local);
                if (wanted[std::size_t(places.nodes[i])] && !world::Transform::decompose(node.local)) losses.push_back({node.key, "its matrix is no rotation, scale and position, which are all that a joint has"});
                continue;
            }
            if (n.has_translation) t.position = {n.translation[0], n.translation[1], n.translation[2]};
            if (n.has_scale) t.scale = {n.scale[0], n.scale[1], n.scale[2]};
            if (n.has_rotation) t.rotation = content::unit({n.rotation[0], n.rotation[1], n.rotation[2], n.rotation[3]});
        }
        addJoints(model, std::move(wanted), rest);
        jointOf.assign(data->nodes_count, -1);
        for (std::size_t i = 0; i < data->nodes_count; ++i)
            if (places.nodes[i] >= 0) jointOf[i] = model.nodes[std::size_t(places.nodes[i])].joint;
    }

    void skins() {
        std::vector<const cgltf_skin*> bound(model.meshes.size());
        std::vector<bool> used(model.meshes.size());
        std::map<std::pair<std::uint32_t, const cgltf_skin*>, std::uint32_t> copies;
        for (std::size_t i = 0; i < data->nodes_count; ++i) {
            const auto& n = data->nodes[i];
            if (!n.mesh || places.nodes[i] < 0) continue;
            auto& node = model.nodes[std::size_t(places.nodes[i])];
            const auto* skin = n.skin;
            if (skin && std::any_of(skin->joints, skin->joints + skin->joints_count, [&](const cgltf_node* j) { return jointOf[indexOf(j)] < 0; })) {
                losses.push_back({node.key, "its skin names joints outside the scene; the mesh keeps its rest pose"});
                skin = nullptr;
            }
            for (auto& mesh : node.meshes) {
                if (model.meshes[mesh].data.skin.joints.empty()) continue;
                if (!used[mesh]) {
                    used[mesh] = true, bound[mesh] = skin;
                } else if (bound[mesh] != skin) {
                    const auto [it, added] = copies.try_emplace({mesh, skin}, std::uint32_t(model.meshes.size()));
                    if (added) {
                        auto copy = model.meshes[mesh];
                        copy.key += "/skin/" + std::to_string(copies.size());
                        spend(copy.key, double(render::bytes(copy.data)));
                        model.meshes.push_back(std::move(copy));
                        bound.push_back(skin);
                        used.push_back(true);
                    }
                    mesh = it->second;
                }
            }
        }
        for (std::size_t i = 0; i < model.meshes.size(); ++i) {
            auto& skin = model.meshes[i].data.skin;
            const auto& key = model.meshes[i].key;
            if (!bound[i]) {
                skin = {};
                continue;
            }
            const auto& from = *bound[i];
            std::vector<float> inverse;
            if (from.inverse_bind_matrices) {
                inverse = data.floats(*from.inverse_bind_matrices, 16, key + "/inverseBindMatrices");
                require(inverse.size() >= from.joints_count * 16, key, "fewer inverse bind matrices than joints");
            }
            for (const auto joint : skin.joints)
                if (joint >= from.joints_count) fail(ErrorCode::OutOfRange, key + "/JOINTS_0", "names joint " + std::to_string(joint) + " of " + std::to_string(from.joints_count));
            for (std::size_t j = 0; j < from.joints_count; ++j) {
                render::MeshSkin::Bind bind{std::uint32_t(jointOf[indexOf(from.joints[j])]), {}};
                if (const auto* m = inverse.empty() ? nullptr : &inverse[j * 16])
                    bind.inverse = {{{{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}}}, {m[12], m[13], m[14]}};
                skin.binds.push_back(bind);
            }
            if (const auto lost = content::tidy(skin)) losses.push_back({key, std::to_string(lost) + " vertices have no joint; they follow the first one"});
        }
    }

    std::vector<std::uint32_t> firstShape;  // By mesh of the file: its first channel.
    std::vector<std::string> owners;
    void shapes() {
        for (std::size_t i = 0; i < data->meshes_count; ++i) {
            const auto& mesh = data->meshes[i];
            firstShape.push_back(std::uint32_t(model.rig.morphs.size()));
            const auto owner = mesh.name ? std::string(mesh.name) : data.key("mesh", i).substr(5);
            for (std::size_t t = 0; mesh.primitives_count && t < mesh.primitives->targets_count; ++t) {
                model.rig.morphs.push_back(t < mesh.target_names_count ? std::string(mesh.target_names[t]) : owner + "/" + std::to_string(t));
                model.rig.morphRest.push_back(t < mesh.weights_count ? mesh.weights[t] : 0);
                owners.push_back(owner);
            }
            for (const auto part : places.meshes[i])
                for (auto& morph : model.meshes[part].data.morphs) morph.channel += firstShape[i];  // Until now its number in the mesh.
        }
        std::set<const cgltf_mesh*> seen;
        for (std::size_t i = 0; i < data->nodes_count; ++i) {
            const auto& n = data->nodes[i];
            if (!n.mesh || places.nodes[i] < 0) continue;
            const bool first = seen.insert(n.mesh).second;
            for (std::size_t t = 0; t < n.weights_count && n.mesh->primitives_count && t < n.mesh->primitives->targets_count; ++t) {
                auto& rest = model.rig.morphRest[firstShape[std::size_t(n.mesh - data->meshes)] + t];
                if (first) rest = n.weights[t];
                else if (rest != n.weights[t]) losses.push_back({model.nodes[std::size_t(places.nodes[i])].key, "shows a mesh of another node with other weights for its shapes; those of the first node count"});
            }
        }
    }

    void add(Clip& clip, Track track, const std::string& where) {
        // A time that comes twice would leave no way from one to the other; the later key counts.
        const auto each = track.width() * (track.between == Track::Between::Cubic ? 3 : 1);
        Track out{track.of, track.between, track.index, {}, {}};
        for (std::size_t k = 0; k < track.times.size(); ++k) {
            if (!out.times.empty() && track.times[k] <= out.times.back()) {
                require(track.times[k] == out.times.back(), where, "the times of an animation must grow");
                out.times.pop_back(), out.values.resize(out.values.size() - each);
            }
            out.times.push_back(track.times[k]);
            out.values.insert(out.values.end(), track.values.begin() + std::ptrdiff_t(k * each), track.values.begin() + std::ptrdiff_t((k + 1) * each));
        }
        clip.seconds = std::max(clip.seconds, out.times.back());
        clip.tracks.push_back(std::move(out));
    }
    void weights(Clip& clip, const cgltf_mesh& mesh, Track track, const std::vector<float>& values, const std::string& where) {
        const std::size_t count = mesh.primitives->targets_count, parts = track.between == Track::Between::Cubic ? 3 : 1;
        require(count && values.size() == track.times.size() * count * parts, where, "weights do not fit the shapes of the mesh");
        for (std::size_t t = 0; t < count; ++t) {
            track.index = firstShape[std::size_t(&mesh - data->meshes)] + std::uint32_t(t);
            track.values.clear();
            for (std::size_t k = 0; k < track.times.size(); ++k)
                for (std::size_t p = 0; p < parts; ++p) track.values.push_back(values[(k * parts + p) * count + t]);
            const auto same = std::find_if(clip.tracks.begin(), clip.tracks.end(), [&](const Track& o) { return o.of == Track::Of::Morph && o.index == track.index; });
            if (same == clip.tracks.end()) add(clip, track, where);
            else if (same->values != track.values) losses.push_back({where, "two nodes move the shape " + model.rig.morphs[track.index] + " of one mesh in different ways; the first one counts"});
        }
    }
    void clips() {
        std::set<std::string> names;
        for (std::size_t i = 0; i < data->animations_count; ++i) {
            const auto& a = data->animations[i];
            Clip clip;
            clip.name = a.name && *a.name ? a.name : "animation" + std::to_string(i);
            if (!names.insert(clip.name).second) names.insert(clip.name += "#" + std::to_string(i));
            const auto key = "animations/" + clip.name;
            std::size_t elsewhere = 0;
            for (const auto& c : std::span(a.channels, a.channels_count)) {
                if (!c.target_node || places.nodes[indexOf(c.target_node)] < 0 || c.target_path == cgltf_animation_path_type_invalid) {
                    ++elsewhere;
                    continue;
                }
                const auto& s = *c.sampler;
                const auto where = key + "/" + model.nodes[std::size_t(places.nodes[indexOf(c.target_node)])].key;
                Track track;
                track.between = s.interpolation == cgltf_interpolation_type_step ? Track::Between::Step : s.interpolation == cgltf_interpolation_type_cubic_spline ? Track::Between::Cubic : Track::Between::Linear;
                track.times = data.floats(*s.input, 1, where + "/input");
                if (track.times.empty()) continue;
                spend(where, double(s.input->count + s.output->count * cgltf_num_components(s.output->type)) * 4);
                if (c.target_path == cgltf_animation_path_type_weights) {
                    track.of = Track::Of::Morph;
                    require(c.target_node->mesh && c.target_node->mesh->primitives_count, where, "moves the shapes of a node without a mesh");
                    weights(clip, *c.target_node->mesh, track, data.floats(*s.output, 1, where + "/output"), where);
                    continue;
                }
                track.of = c.target_path == cgltf_animation_path_type_rotation ? Track::Of::Rotation : c.target_path == cgltf_animation_path_type_scale ? Track::Of::Scale : Track::Of::Position;
                track.index = std::uint32_t(jointOf[indexOf(c.target_node)]);
                track.values = data.floats(*s.output, track.width(), where + "/output");
                require(track.values.size() == track.times.size() * track.width() * (track.between == Track::Between::Cubic ? 3 : 1), where, "output does not fit input");
                if (track.of == Track::Of::Rotation && track.between != Track::Between::Cubic)
                    for (std::size_t k = 0; k < track.values.size(); k += 4) {
                        const auto q = content::unit({track.values[k], track.values[k + 1], track.values[k + 2], track.values[k + 3]});
                        track.values[k] = q.x, track.values[k + 1] = q.y, track.values[k + 2] = q.z, track.values[k + 3] = q.w;
                    }
                const auto same = std::any_of(clip.tracks.begin(), clip.tracks.end(), [&](const Track& o) { return o.of == track.of && o.index == track.index; });
                if (same) losses.push_back({where, "a second track for the same property is left out"});
                else add(clip, std::move(track), where);
            }
            if (const auto own = ownExtras(a.extras.data); own && own->value("seconds", 0.f) > clip.seconds) clip.seconds = own->value("seconds", 0.f);
            if (elsewhere) losses.push_back({key, std::to_string(elsewhere) + " track(s) for something that is not a node of the scene are left out"});
            model.clips.push_back(std::move(clip));
        }
    }
};
}  // namespace

void readBends(const GltfData& data, const cgltf_primitive& p, const std::string& key, const Spend& spend, render::MeshData& mesh) {
    const auto count = render::vertexCount(mesh);
    std::vector<std::vector<float>> joints, weights;
    for (int set = 0;; ++set) {
        const auto *j = cgltf_find_accessor(&p, cgltf_attribute_type_joints, set), *w = cgltf_find_accessor(&p, cgltf_attribute_type_weights, set);
        if (!j || !w) break;
        const auto where = key + "/JOINTS_" + std::to_string(set);
        require(j->count == count && w->count == count, where, "attributes differ in length");
        spend(where, double(count) * 24);
        joints.push_back(data.floats(*j, 4, where)), weights.push_back(data.floats(*w, 4, where));
    }
    auto& skin = mesh.skin;
    skin.perVertex = std::uint32_t(joints.size() * 4);
    for (std::size_t v = 0; v < count && skin.perVertex; ++v)
        for (std::size_t set = 0; set < joints.size(); ++set)
            for (std::size_t k = v * 4; k < v * 4 + 4; ++k) skin.joints.push_back(std::uint16_t(joints[set][k])), skin.weights.push_back(std::max(0.f, weights[set][k]));
    for (std::size_t t = 0; t < p.targets_count; ++t) {
        render::MeshMorph morph;
        morph.channel = std::uint32_t(t);
        for (const auto& a : std::span(p.targets[t].attributes, p.targets[t].attributes_count)) {
            const auto where = key + "/targets/" + std::to_string(t) + "/" + (a.name ? a.name : "");
            auto* to = a.type == cgltf_attribute_type_position ? &morph.positions : a.type == cgltf_attribute_type_normal ? &morph.normals : a.type == cgltf_attribute_type_tangent ? &morph.tangents : nullptr;
            if (!to) continue;
            require(a.data->count == count, where, "attributes differ in length");
            spend(where, double(count) * 12);
            *to = vectors(data.floats(*a.data, 3, where));
        }
        content::tidy(morph, count);
        if (!morph.positions.empty()) mesh.morphs.push_back(std::move(morph));
    }
}

void readRig(const GltfData& data, const GltfPlaces& places, const Spend& spend, std::vector<Loss>& losses, ModelAsset& model) {
    Builder b{data, places, spend, losses, model, {}, {}, {}};
    b.joints();
    b.skins();
    b.shapes();
    b.clips();
    joinShapes(model, b.owners);
    settleSkins(model);
    dropJointNodes(model);
}
}
