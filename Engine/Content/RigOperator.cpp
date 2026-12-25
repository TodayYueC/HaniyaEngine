// gen.rig: skeletons and clips that code makes, for models from anywhere.
#include "Raw.hpp"
#include <haniya/content/Codec.hpp>
#include <algorithm>
#include <stdexcept>

namespace haniya::content {
namespace {
Error invalid(std::string field, std::string text) { return {ErrorCode::InvalidValue, std::move(field), std::move(text)}; }

// What an operator was given as one encoded model.
Result<ModelAsset> given(const Request& r, std::string_view name) {
    const auto* bytes = r.blob(name);
    if (!bytes) return ModelAsset{};
    auto value = decodeValue(*bytes, std::string(name));
    if (auto* error = std::get_if<Error>(&value)) return *error;
    return std::get<ModelAsset>(std::get<Value>(std::move(value)));
}

// "#3" is the fourth one where nothing has that name.
std::optional<std::uint32_t> find(const std::string& name, std::size_t count, const std::function<const std::string&(std::size_t)>& nameOf) {
    for (std::size_t i = 0; i < count; ++i) if (nameOf(i) == name) return std::uint32_t(i);
    if (!name.starts_with('#') || name.size() < 2 || name.find_first_not_of("0123456789", 1) != name.npos) return {};
    const auto at = std::stoull(name.substr(1));
    return at < count ? std::optional(std::uint32_t(at)) : std::nullopt;
}

Status bindAsItStands(ModelAsset& model) {
    const auto joints = restJoints(model.rig);
    std::vector<base::Affine> nodes;
    std::vector<bool> done(model.meshes.size());
    for (const auto& node : model.nodes) {
        nodes.push_back((node.parent < 0 ? base::Affine{} : nodes[std::size_t(node.parent)]) * node.local);
        for (const auto m : node.meshes) {
            if (done[m]) continue;
            done[m] = true;
            for (auto& bind : model.meshes[m].data.skin.binds) {
                if (bind.joint >= joints.size()) return Error{ErrorCode::OutOfRange, "joints", "the mesh " + model.meshes[m].key + " follows joint " + std::to_string(bind.joint) + ", but there are " + std::to_string(joints.size())};
                const auto back = joints[bind.joint].inverse();
                if (!back) return invalid("joints/" + model.rig.joints[bind.joint].name, "a scale of 0 at rest leaves nothing to bind to");
                bind.inverse = *back * nodes.back();
            }
        }
    }
    return {};
}

Result<Value> rig(const Request& r) {
    auto model = std::get<ModelAsset>(*r.inputs[0]);
    auto read = given(r, "rig");
    if (auto* error = std::get_if<Error>(&read)) return *error;
    auto& own = std::get<ModelAsset>(read);
    std::vector<std::uint32_t> joints, morphs;  // From the numbers that the tracks use to those of the model.
    if (r.params.at("replace") != 0) {
        model.rig.base = {};
        model.rig.joints = own.rig.joints;
        std::erase_if(model.clips, [](const Clip& c) { return std::any_of(c.tracks.begin(), c.tracks.end(), [](const Track& t) { return t.of != Track::Of::Morph; }); });
        for (auto& node : model.nodes) node.joint = -1;
        if (auto error = bindAsItStands(model)) return *error;
    }
    for (const auto& j : own.rig.joints) {
        const auto at = find(j.name, model.rig.joints.size(), [&](std::size_t i) -> const std::string& { return model.rig.joints[i].name; });
        if (!at && r.params.at("replace") == 0) return Error{ErrorCode::MissingInput, "clips", "the model has no joint named " + j.name};
        joints.push_back(r.params.at("replace") != 0 ? std::uint32_t(joints.size()) : *at);
    }
    for (const auto& name : own.rig.morphs) {
        const auto at = find(name, model.rig.morphs.size(), [&](std::size_t i) -> const std::string& { return model.rig.morphs[i]; });
        if (!at) return Error{ErrorCode::MissingInput, "clips", "the model has no shape named " + name};
        morphs.push_back(*at);
    }
    for (auto& clip : own.clips) {
        for (auto& t : clip.tracks) {
            t.index = (t.of == Track::Of::Morph ? morphs : joints)[t.index];
            clip.seconds = std::max(clip.seconds, t.times.empty() ? 0.f : t.times.back());
        }
        const auto same = std::find_if(model.clips.begin(), model.clips.end(), [&](const Clip& c) { return c.name == clip.name; });
        if (same == model.clips.end()) model.clips.push_back(std::move(clip));
        else *same = std::move(clip);
    }
    if (auto error = validate(model)) return *error;
    return Value{std::move(model)};
}
}  // namespace

Status addBendsTo(ModelAsset& model, const Request& r) {
    auto read = given(r, "bends");
    if (auto* error = std::get_if<Error>(&read)) return *error;
    auto& from = std::get<ModelAsset>(read);
    if (from.meshes.empty()) return {};
    auto& data = model.meshes[0].data;
    data.skin = std::move(from.meshes[0].data.skin), data.morphs = std::move(from.meshes[0].data.morphs);
    if (const auto lost = tidy(data.skin)) return invalid("skin.weights", std::to_string(lost) + " vertices have no weight above 0; each has to follow a joint");
    std::uint32_t most = 0;
    for (const auto& bind : data.skin.binds) most = std::max(most, bind.joint + 1);
    for (std::uint32_t i = 0; i < most; ++i) model.rig.joints.push_back({"joint" + std::to_string(i), -1, {}});
    for (auto& m : data.morphs) {
        if (std::any_of(model.rig.morphs.begin(), model.rig.morphs.end(), [&](const std::string& name) { return name == m.name; })) return invalid("morphs", "two shapes are named " + m.name);
        m.channel = std::uint32_t(model.rig.morphs.size());
        model.rig.morphs.push_back(m.name), model.rig.morphRest.push_back(0);
        const auto count = std::size_t(render::vertexCount(data));
        if (m.positions.size() + m.first > count) return invalid("morphs/" + m.name, "moves more vertices than the mesh has");
        tidy(m, count);
        if (m.normals.empty()) morphNormals(data, m);
    }
    return {};
}

void addRigOperator(Registry& registry) {
    Operator op{1, {{"replace", 0}}, 1, rig};
    op.inputKinds = {"model"}, op.outputKind = "model", op.category = "modeling";
    op.blobs["rig"] = Element::Bytes;
    op.paramMeta["replace"].boolean = true;
    op.paramMeta["replace"].description = "Whether the joints are the skeleton of the model from now on; set by giving joints.";
    op.summary = "Give a model a skeleton, animation clips or both. joints replaces the skeleton and binds every mesh with a skin to it as it stands; clips adds animations, also to models from files.";
    op.example = "gen.rig(gen.mesh({ positions, indices, skin: { joints, weights } }), { joints: [{ name: \"Hips\", position: [0, 1, 0] }, { name: \"Head\", parent: \"Hips\", position: [0, 0.6, 0] }], clips: [{ name: \"Nod\", tracks: [{ joint: \"Head\", property: \"rotation\", times: [0, 1], values: [0, 0, 0, 1, 0.2, 0, 0, 0.98] }] }] })";
    if (auto error = registry.add("rig", std::move(op))) throw std::logic_error(error->message);
}
}
