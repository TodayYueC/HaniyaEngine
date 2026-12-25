// Skins, blend shapes and animations of FBX.
#include "Fbx.hpp"
#include <algorithm>
#include <cmath>

namespace haniya::formats::fbx {
void failed(const ufbx_error& e) {
    std::string why(text(e.description));
    if (e.info_length) why += why.empty() ? std::string(e.info, e.info_length) : " (" + std::string(e.info, e.info_length) + ")";
    const bool memory = e.type == UFBX_ERROR_MEMORY_LIMIT || e.type == UFBX_ERROR_OUT_OF_MEMORY || e.type == UFBX_ERROR_ALLOCATION_LIMIT;
    fail(memory ? ErrorCode::OutOfRange : e.type == UFBX_ERROR_UNSUPPORTED_VERSION ? ErrorCode::Unsupported : ErrorCode::Corrupt, {},
         memory ? why + "; raise limits.resourceMemoryMiB in project.haniya" : why);
}

namespace {
using content::Clip;
using content::Track;

world::Transform placeOf(const ufbx_transform& t) {
    return {vec(t.translation), content::unit({float(t.rotation.x), float(t.rotation.y), float(t.rotation.z), float(t.rotation.w)}), vec(t.scale)};
}
void put(std::vector<float>& to, const ufbx_vec3& v) { to.insert(to.end(), {float(v.x), float(v.y), float(v.z)}); }
void put(std::vector<float>& to, const ufbx_quat& v) {
    const auto q = content::unit({float(v.x), float(v.y), float(v.z), float(v.w)});
    to.insert(to.end(), {q.x, q.y, q.z, q.w});
}

struct Baked {
    void operator()(ufbx_baked_anim* a) const { ufbx_free_baked_anim(a); }
};
using Bake = std::unique_ptr<ufbx_baked_anim, Baked>;

struct Builder {
    ModelAsset& model;
    const ufbx_scene& scene;
    const Places& places;
    const Settings& settings;
    std::vector<Loss>& losses;

    template<class Keys> std::optional<Track> track(Track::Of of, const Keys& keys, bool constant, std::initializer_list<float> rest) const {
        Track out{of, Track::Between::Linear, 0, {}, {}};
        for (const auto& key : keys) {
            const auto time = float(key.time);
            const auto width = out.width();
            if (!out.times.empty() && time <= out.times.back()) out.times.pop_back(), out.values.resize(out.values.size() - width);
            out.times.push_back(time);
            put(out.values, key.value);
            if (constant) break;
        }
        if (out.times.empty() || (constant && std::equal(rest.begin(), rest.end(), out.values.begin(), [](float a, float b) { return std::abs(a - b) <= 1e-6f * std::max(1.f, std::abs(a)); }))) return {};
        return out;
    }

    void read() {
        std::vector<world::Transform> rest(model.nodes.size());
        std::vector<bool> wanted(model.nodes.size());
        for (const auto* node : scene.nodes)
            if (const auto at = places.nodes[node->typed_id]; at >= 0) rest[std::size_t(at)] = placeOf(node->local_transform);
        for (const auto& [mesh, parts] : places.meshes)
            if (mesh->skin_deformers.count && !parts.empty())
                for (const auto* cluster : mesh->skin_deformers.data[0]->clusters)
                    if (const auto at = places.nodes[cluster->bone_node->typed_id]; at >= 0) wanted[std::size_t(at)] = true;

        std::map<const ufbx_blend_channel*, std::uint32_t> shapes;
        std::vector<std::string> owners;
        for (const auto& [mesh, parts] : places.meshes) {
            const auto first = std::uint32_t(model.rig.morphs.size());
            if (parts.empty()) continue;
            for (const auto* deformer : mesh->blend_deformers)
                for (const auto* channel : deformer->channels) {
                    shapes.emplace(channel, std::uint32_t(model.rig.morphs.size()));
                    model.rig.morphs.emplace_back(text(channel->name));
                    model.rig.morphRest.push_back(float(channel->weight / full(*channel)));
                    owners.push_back(model.meshes[parts[0]].key.substr(5));
                }
            for (const auto part : parts)
                for (auto& morph : model.meshes[part].data.morphs) morph.channel += first;
        }

        std::vector<std::vector<std::pair<std::int32_t, Track>>> moves;  // By clip: tracks by node of the model, until there are joints.
        for (const auto* stack : scene.anim_stacks) {
            ufbx_bake_opts options{};
            options.temp_allocator.memory_limit = options.result_allocator.memory_limit = std::max<std::size_t>(settings.limit.bytes, 1);
            options.trim_start_time = true;
            options.key_reduction_enabled = options.key_reduction_rotation = true;
            ufbx_error error;
            const Bake bake(ufbx_bake_anim(&scene, stack->anim, &options, &error));
            if (!bake) failed(error);
            Clip clip;
            clip.name = stack->name.length ? std::string(text(stack->name)) : "animation" + std::to_string(stack->typed_id);
            clip.seconds = float(bake->playback_duration);
            std::vector<std::pair<std::int32_t, Track>> own;
            for (const auto& node : bake->nodes) {
                const auto at = places.nodes[node.typed_id];
                if (at < 0) continue;
                const auto& r = rest[std::size_t(at)];
                for (auto& t : {track(Track::Of::Position, node.translation_keys, node.constant_translation, {r.position.x, r.position.y, r.position.z}),
                                track(Track::Of::Rotation, node.rotation_keys, node.constant_rotation, {r.rotation.x, r.rotation.y, r.rotation.z, r.rotation.w}),
                                track(Track::Of::Scale, node.scale_keys, node.constant_scale, {r.scale.x, r.scale.y, r.scale.z})})
                    if (t) own.emplace_back(at, *t), wanted[std::size_t(at)] = true;
            }
            for (const auto& element : bake->elements) {
                const auto* channel = ufbx_as_blend_channel(scene.elements.data[element.element_id]);
                const auto shape = channel ? shapes.find(channel) : shapes.end();
                if (shape == shapes.end()) continue;
                for (const auto& prop : element.props) {
                    if (text(prop.name) != "DeformPercent") continue;
                    Track t{Track::Of::Morph, Track::Between::Linear, shape->second, {}, {}};
                    for (const auto& key : prop.keys) {
                        const auto time = float(key.time);
                        if (!t.times.empty() && time <= t.times.back()) t.times.pop_back(), t.values.pop_back();
                        t.times.push_back(time), t.values.push_back(float(key.value.x / 100 / full(*channel)));
                        if (prop.constant_value) break;
                    }
                    if (!t.times.empty()) clip.tracks.push_back(std::move(t));
                }
            }
            for (const auto& [at, t] : own) clip.seconds = std::max(clip.seconds, t.times.back());
            for (const auto& t : clip.tracks) clip.seconds = std::max(clip.seconds, t.times.back());
            if (own.empty() && clip.tracks.empty()) continue;  // Files often have an empty one.
            model.clips.push_back(std::move(clip));
            moves.push_back(std::move(own));
        }

        addJoints(model, std::move(wanted), rest);
        for (std::size_t i = 0; i < moves.size(); ++i)
            for (auto& [at, t] : moves[i]) {
                t.index = std::uint32_t(model.nodes[std::size_t(at)].joint);
                model.clips[i].tracks.push_back(std::move(t));
            }
        std::set<std::string> names;
        for (std::size_t i = 0; i < model.clips.size(); ++i)
            if (!names.insert(model.clips[i].name).second) names.insert(model.clips[i].name += "#" + std::to_string(i));
        for (const auto& [mesh, parts] : places.meshes)
            for (const auto part : parts) bind(*mesh, model.meshes[part]);
        restAsBound();
        joinShapes(model, owners);
        settleSkins(model);
        dropJointNodes(model);
    }

    // Files keep joints as they happened to be when they were saved. At rest they are where the skin was put on them, as in other
    // formats; clips that say nothing about a joint still leave it where the file has it.
    void restAsBound() {
        auto& joints = model.rig.joints;
        std::vector<base::Affine> nodes;
        for (const auto& node : model.nodes) nodes.push_back((node.parent < 0 ? base::Affine{} : nodes[std::size_t(node.parent)]) * node.local);
        std::vector<std::optional<base::Affine>> bound(joints.size());
        for (const auto& [mesh, parts] : places.meshes) {
            const auto at = mesh->instances.count ? places.nodes[mesh->instances.data[0]->typed_id] : -1;
            if (at < 0) continue;
            for (const auto part : parts)
                for (const auto& b : model.meshes[part].data.skin.binds)
                    if (const auto back = b.inverse.inverse(); back && !bound[b.joint]) bound[b.joint] = nodes[std::size_t(at)] * *back;
        }
        std::vector<base::Affine> now;
        for (std::size_t j = 0; j < joints.size(); ++j) {
            const auto parent = joints[j].parent < 0 ? base::Affine{} : now[std::size_t(joints[j].parent)];
            const auto was = joints[j].rest;
            if (const auto up = parent.inverse(); up && bound[j]) joints[j].rest = content::nearest(*up * *bound[j]);
            now.push_back(parent * joints[j].rest.matrix());
            const auto& is = joints[j].rest;
            const float turned = std::abs(was.rotation.x * is.rotation.x + was.rotation.y * is.rotation.y + was.rotation.z * is.rotation.z + was.rotation.w * is.rotation.w);
            const std::tuple<Track::Of, bool, std::vector<float>> parts[]{
                {Track::Of::Position, base::length(was.position - is.position) > 1e-5f, {was.position.x, was.position.y, was.position.z}},
                {Track::Of::Rotation, turned < .9999999f, {was.rotation.x, was.rotation.y, was.rotation.z, was.rotation.w}},
                {Track::Of::Scale, base::length(was.scale - is.scale) > 1e-5f, {was.scale.x, was.scale.y, was.scale.z}}};
            for (auto& clip : model.clips)
                for (const auto& [of, differs, value] : parts)
                    if (differs && std::none_of(clip.tracks.begin(), clip.tracks.end(), [&, of = of](const Track& t) { return t.of == of && t.index == j; }))
                        clip.tracks.push_back({of, Track::Between::Linear, std::uint32_t(j), {0}, value});
        }
    }

    // The weight at which the last shape of a channel is there as a whole.
    static double full(const ufbx_blend_channel& channel) {
        const auto& keys = channel.keyframes;
        return keys.count && keys.data[keys.count - 1].target_weight > 0 ? double(keys.data[keys.count - 1].target_weight) : 1;
    }

    void bind(const ufbx_mesh& mesh, MeshAsset& to) const {
        auto& skin = to.data.skin;
        if (skin.joints.empty()) return;
        for (const auto* cluster : mesh.skin_deformers.data[0]->clusters) {
            const auto at = places.nodes[cluster->bone_node->typed_id];
            if (at < 0) {
                losses.push_back({to.key, "its joint " + std::string(text(cluster->bone_node->name)) + " is not in the scene; the mesh keeps its rest pose"});
                skin = {};
                return;
            }
            const auto& m = cluster->geometry_to_bone;
            skin.binds.push_back({std::uint32_t(model.nodes[std::size_t(at)].joint), {{vec(m.cols[0]), vec(m.cols[1]), vec(m.cols[2])}, vec(m.cols[3])}});
        }
        if (const auto lost = content::tidy(skin)) losses.push_back({to.key, std::to_string(lost) + " vertices have no joint; they follow the first one"});
    }
};
}  // namespace

void addBends(const ufbx_mesh& mesh, const std::vector<std::uint32_t>& from, const std::string& key, render::MeshData& to, std::vector<Loss>& losses) {
    if (mesh.skin_deformers.count) {
        const auto& skin = *mesh.skin_deformers.data[0];
        if (mesh.skin_deformers.count > 1) losses.push_back({key, "only the first of its " + std::to_string(mesh.skin_deformers.count) + " skins is used"});
        if (skin.skinning_method == UFBX_SKINNING_METHOD_DUAL_QUATERNION || skin.skinning_method == UFBX_SKINNING_METHOD_BLENDED_DQ_LINEAR)
            losses.push_back({key, "is bent by dual quaternions in the other program and by matrices here, which makes strongly twisted joints thinner"});
        require(skin.clusters.count <= 65536, key, "more than 65536 joints for one mesh");
        if (skin.clusters.count) {
            to.skin.perVertex = std::uint32_t(std::max<std::size_t>(1, skin.max_weights_per_vertex));
            to.skin.joints.resize(from.size() * to.skin.perVertex), to.skin.weights.resize(from.size() * to.skin.perVertex);
            for (std::size_t v = 0; v < from.size(); ++v) {
                if (from[v] >= skin.vertices.count) continue;
                const auto& own = skin.vertices.data[from[v]];
                for (std::uint32_t i = 0; i < own.num_weights; ++i) {
                    const auto& w = skin.weights.data[own.weight_begin + i];
                    to.skin.joints[v * to.skin.perVertex + i] = std::uint16_t(w.cluster_index);
                    to.skin.weights[v * to.skin.perVertex + i] = std::max(0.f, float(w.weight));
                }
            }
        }
    }
    std::uint32_t at = 0;
    for (const auto* deformer : mesh.blend_deformers)
        for (const auto* channel : deformer->channels) {
            const auto number = at++;
            if (!channel->target_shape) continue;
            if (channel->keyframes.count > 1) losses.push_back({key + "/" + std::string(text(channel->name)), "only the last of its " + std::to_string(channel->keyframes.count) + " shapes in between is used"});
            const auto& shape = *channel->target_shape;
            render::MeshMorph morph;
            morph.channel = number;
            morph.positions.resize(from.size()), morph.normals.resize(from.size());
            for (std::size_t v = 0; v < from.size(); ++v) {
                const auto offset = ufbx_get_blend_shape_offset_index(&shape, from[v]);
                if (offset == UFBX_NO_INDEX) continue;
                const auto weight = offset < shape.offset_weights.count ? float(shape.offset_weights.data[offset]) : 1;
                morph.positions[v] = vec(shape.position_offsets.data[offset]) * weight;
                if (offset < shape.normal_offsets.count) morph.normals[v] = vec(shape.normal_offsets.data[offset]) * weight;
            }
            content::tidy(morph, from.size());
            if (morph.normals.empty()) content::morphNormals(to, morph);
            to.morphs.push_back(std::move(morph));
        }
}

void readRig(ModelAsset& model, const ufbx_scene& scene, const Places& places, const Settings& settings, std::vector<Loss>& losses) { Builder{model, scene, places, settings, losses}.read(); }
}
