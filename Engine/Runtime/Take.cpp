// Something of a scene as a model of its own, for files that stand without the code.
#include "Placement.hpp"
#include <algorithm>

namespace haniya::runtime {
namespace {
using content::ModelAsset;

template<class Index> std::string freeName(std::set<std::string>& taken, std::string name, Index index) {
    if (!taken.insert(name).second) taken.insert(name += "#" + std::to_string(index));
    return name;
}

// Collects content into one model; what several parts share stays shared.
class Collector {
public:
    Collector(const script::Host& host, ModelAsset& out) : host_(host), out_(out) {}

    // The skeleton of a model that was placed at `place`, once for each part `of` that its pose would belong to.
    void skeleton(std::int32_t of, const ModelAsset& model, const base::Affine& place) {
        const auto [it, added] = skeletons_.try_emplace(of);
        if (!added) return;
        it->second = content::joinRig(out_, model, place);
    }

    // `skeleton` is what `skeleton` was called with; -1 leaves a mesh that bends as it is at rest.
    Result<std::uint32_t> mesh(const render::MeshInstance& shown, std::int32_t skeleton) {
        const auto from = host_.sourceOf(shown.mesh);
        if (!from) return Error{ErrorCode::MissingInput, "mesh", "is not content of the project"};
        const auto& mesh = std::get<ModelAsset>(*from->value).meshes[from->index];
        std::vector<std::uint32_t> worn;
        for (std::size_t slot = 0; slot < mesh.materials.size(); ++slot) {
            auto made = material(shown.materials[slot]);
            if (auto* error = std::get_if<Error>(&made)) return *error;
            worn.push_back(std::get<std::uint32_t>(made));
        }
        const auto [it, added] = meshes_.try_emplace({&mesh, skeleton, worn}, std::uint32_t(out_.meshes.size()));
        if (!added) return it->second;
        auto copy = mesh;
        copy.name = freeName(names_[0], mesh.name.empty() ? from->key : mesh.name, it->second);
        copy.key = "mesh/" + copy.name;
        copy.materials = std::move(worn);
        if (skeleton < 0) copy.data.skin = {}, copy.data.morphs.clear();
        else content::follow(copy.data, out_.rig, skeletons_.at(skeleton));
        out_.meshes.push_back(std::move(copy));
        return it->second;
    }

private:
    Result<std::uint32_t> material(render::MaterialHandle handle) {
        const auto [it, added] = materials_.try_emplace({handle.slot, handle.generation}, std::uint32_t(out_.materials.size()));
        if (!added) return it->second;
        const auto from = host_.sourceOf(handle);
        if (!from) return Error{ErrorCode::MissingInput, "material", "is not content of the project"};
        content::MaterialAsset made;
        if (const auto* model = std::get_if<ModelAsset>(from->value.get())) {
            made = model->materials[from->index];
            for (auto& slot : made.textures) slot.image = image(from->value, model->images[slot.image]);
        } else {
            const auto& surface = std::get<content::SurfaceAsset>(*from->value);
            made.data = surface.data;
            made.name = from->key;
            for (const auto& t : surface.textures) {
                const auto value = host_.content(t.image);
                const auto& source = std::get<content::ImageAsset>(*value);
                made.textures.push_back({t.name, image(value, source), source.usage, "rgba", t.ofShader});
            }
        }
        made.name = freeName(names_[1], made.name.empty() ? from->key : made.name, it->second);
        made.key = "material/" + made.name;
        out_.materials.push_back(std::move(made));
        return it->second;
    }
    std::uint32_t image(const std::shared_ptr<const content::Value>& keep, const content::ImageAsset& source) {
        const auto [it, added] = images_.try_emplace(&source, std::uint32_t(out_.images.size()));
        if (added) out_.images.push_back(source), kept_.push_back(keep);
        return it->second;
    }

    const script::Host& host_;
    ModelAsset& out_;
    std::set<std::string> names_[2];
    std::map<std::int32_t, content::RigPlace> skeletons_;
    std::map<std::tuple<const content::MeshAsset*, std::int32_t, std::vector<std::uint32_t>>, std::uint32_t> meshes_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> materials_;
    std::map<const content::ImageAsset*, std::uint32_t> images_;
    std::vector<std::shared_ptr<const content::Value>> kept_;
};
}  // namespace

Result<Taken> Placement::take(std::string_view object, std::string_view member) {
    const auto found = names_.find(object);
    if (found == names_.end()) return Error{ErrorCode::MissingInput, std::string(object), "the scene has no such object"};
    const auto& shown = *found->second;
    auto made = edited(shown);
    if (auto* error = std::get_if<Error>(&made)) return *error;
    const auto& parts = std::get<Parts>(made);
    const auto where = shown.object.name + (member.empty() ? "" : "/" + std::string(member));
    const auto top = std::find_if(parts.begin(), parts.end(), [&](const Part& p) { return p.member == member; });
    if (top == parts.end()) return Error{ErrorCode::MissingInput, where, "there is no such member"};

    Taken out;
    Collector content(host_, out.model);
    const auto first = std::size_t(top - parts.begin());
    // The object itself stays where it is; only what it shows is taken, unless it shows something by itself.
    const bool group = member.empty() && !top->mesh && !top->light && !top->lens && !top->canvas && top->components.empty();
    const auto cut = member.rfind('/') == member.npos ? 0 : member.rfind('/') + 1;
    const auto named = [&](const std::string& name) {
        if (name.empty()) return shown.object.name;
        return member.empty() && !group ? shown.object.name + "/" + name : name.substr(cut);
    };
    std::vector<std::int32_t> index(parts.size(), -1);
    std::map<std::string, std::string> keys;  // Of the nodes, by member.
    for (std::size_t i = first; i < parts.size(); ++i) {
        const auto& part = parts[i];
        const bool root = i == first, under = !root && part.parent >= std::int32_t(first) && (index[std::size_t(part.parent)] >= 0 || (group && part.parent == std::int32_t(first)));
        if ((root && group) || (!root && !under)) continue;
        content::NodeAsset node;
        node.name = named(part.member);
        node.key = "node/" + node.name;
        node.parent = root ? -1 : index[std::size_t(part.parent)];
        if (!root) node.local = part.local.matrix();
        auto& own = node.object.emplace();
        if (part.mesh) {
            auto skeleton = part.skeleton;
            const auto from = host_.sourceOf(part.mesh->mesh);
            const auto* model = from ? std::get_if<ModelAsset>(from->value.get()) : nullptr;
            if (!model || !model->meshes[from->index].data.bends()) skeleton = -1;
            else if (skeleton < std::int32_t(first) || (index[std::size_t(skeleton)] < 0 && !(group && skeleton == std::int32_t(first)))) {
                out.losses.push_back({node.name, "a mesh that bends, without the skeleton it belongs to; it stands still now"});
                skeleton = -1;
            } else {
                base::Affine place;
                for (auto at = index[std::size_t(skeleton)]; at >= 0; at = out.model.nodes[std::size_t(at)].parent) place = out.model.nodes[std::size_t(at)].local * place;
                content.skeleton(skeleton, *model, place);
            }
            auto mesh = content.mesh(*part.mesh, skeleton);
            if (auto* error = std::get_if<Error>(&mesh)) return Error{error->code, where + ": " + part.member, error->path + " " + error->message};
            node.meshes = {std::get<std::uint32_t>(mesh)};
            const auto& m = *part.mesh;
            own.tint = m.tint, own.params = m.params, own.layers = m.layers, own.castShadows = m.castShadows, own.pickable = m.pickable;
        }
        own.visible = !part.hidden;
        own.light = part.light, own.lens = part.lens, own.canvas = part.canvas, own.components = part.components;
        index[i] = std::int32_t(out.model.nodes.size());
        keys.emplace(part.member, node.key);
        out.model.nodes.push_back(std::move(node));
    }
    for (auto& node : out.model.nodes)
        for (auto& c : node.object->components)
            for (auto& [field, value] : c.fields) {
                auto* to = std::get_if<content::SceneMember>(&value);
                if (!to || to->key.empty()) continue;
                const auto it = keys.find(to->key == shown.object.only ? std::string{} : to->key);
                if (it == keys.end()) out.losses.push_back({node.name, c.name + "." + field + " named " + to->key + ", which is not taken along, and names nothing now"});
                to->key = it == keys.end() ? std::string{} : it->second;
            }
    if (out.model.nodes.empty()) return Error{ErrorCode::InvalidValue, where, "shows nothing"};
    if (!member.empty()) {
        base::Affine place;
        for (auto at = std::int32_t(first); at > 0; at = parts[std::size_t(at)].parent) place = parts[std::size_t(at)].local.matrix() * place;
        // What a transform cannot hold, because a parent is scaled unevenly, stays in the model.
        if (const auto whole = world::Transform::decompose(place)) out.place = *whole;
        else out.place.position = place.origin, place.origin = {}, out.model.nodes.front().local = out.model.rig.base = place;
    }
    if (auto error = content::normalize(out.model)) return Error{error->code, where, error->path + ": " + error->message};
    return out;
}
}
