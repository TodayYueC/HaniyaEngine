// What code and files say about a placed object, and what people changed about it.
#include "PlacedFields.hpp"
#include <haniya/script/ModelParts.hpp>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace haniya::runtime {
Status Placement::wear(render::MeshInstance& mesh, const std::vector<std::string>& materials) const {
    if (materials.empty()) return {};
    const auto slots = std::max<std::size_t>(mesh.materials.size(), 1);
    for (std::size_t slot = 0; slot < slots; ++slot) {
        const auto& key = materials.size() == 1 ? materials[0] : slot < materials.size() ? materials[slot] : std::string{};
        if (key.empty()) continue;
        const auto found = host_.material(key);
        if (!found) return Error{ErrorCode::MissingInput, "material", "no material named " + key + " is defined"};
        mesh.materials[slot] = *found;
    }
    return {};
}

Status Placement::addModel(std::vector<Part>& out, std::int32_t under, const std::string& prefix, const script::Host::Model& model, const render::MeshInstance& look,
                           const std::vector<std::string>& materials, bool meters) const {
    const auto base = std::int32_t(out.size());
    const auto name = [&](const std::string& member) { return prefix.empty() ? member : prefix + "/" + member; };
    for (const auto& each : script::modelParts(*model.model)) {
        Part part;
        part.member = name(each.name);
        part.owner = name(model.model->nodes[std::size_t(each.node)].key);
        part.parent = each.parent < 0 ? under : base + each.parent;
        part.moves = each.isNode;
        part.local = each.local;
        part.location = out[std::size_t(under)].location;
        if (const auto& own = model.model->nodes[std::size_t(each.node)].object; own && each.isNode) {
            part.hidden = !own->visible;
            part.light = own->light, part.lens = own->lens, part.canvas = own->canvas;
            part.components = own->components;
            for (auto& c : part.components)
                for (auto& [field, value] : c.fields)
                    if (auto* member = std::get_if<content::SceneMember>(&value); member && !member->key.empty()) member->key = name(member->key);
        }
        if (each.parent < 0 && meters && model.model->facts.units == "pixel") part.local.scale = part.local.scale * .01f;
        if (each.mesh >= 0) {
            part.mesh = look;
            if (const auto& own = model.model->nodes[std::size_t(each.node)].object) {
                // What it was when it was taken out of a scene, unless the object that shows it says otherwise.
                const render::MeshInstance plain;
                if (look.tint == plain.tint) part.mesh->tint = own->tint;
                if (look.params == plain.params) part.mesh->params = own->params;
                if (look.layers == plain.layers) part.mesh->layers = own->layers;
                part.mesh->castShadows = own->castShadows && look.castShadows, part.mesh->pickable = own->pickable && look.pickable;
            }
            part.mesh->mesh = model.meshes[std::size_t(each.mesh)];
            const auto& own = model.model->meshes[std::size_t(each.mesh)].materials;
            for (std::size_t slot = 0; slot < own.size(); ++slot) part.mesh->materials[slot] = model.materials[own[slot]];
            part.materials = materials;
            if (auto error = wear(*part.mesh, materials)) return error;
        }
        out.push_back(std::move(part));
    }
    return {};
}

Status Placement::addMap(std::vector<Part>& out, const Shown& shown, const content::SceneAsset& map) const {
    std::vector<std::optional<script::Host::Model>> models;
    for (const auto& key : map.assets) models.push_back(host_.model(key));
    std::vector<std::int32_t> at;
    for (const auto& object : map.objects) {
        Part part;
        part.member = part.owner = object.key;
        part.parent = object.parent < 0 ? 0 : at[std::size_t(object.parent)];
        part.local = object.local;
        part.hidden = !object.visible;
        part.light = object.light, part.lens = object.lens, part.canvas = object.canvas;
        part.components = object.components;
        part.location = object.location.empty() ? shown.location : object.location;
        for (const auto m : object.materials) part.materials.push_back(map.assets[m]);
        render::MeshInstance look;
        look.tint = object.tint, look.params = object.params, look.layers = object.layers;
        look.castShadows = object.castShadows, look.pickable = object.pickable;
        const auto wrong = [&](const Error& e) { return Error{e.code, part.location, object.key + ": " + e.path + ": " + e.message}; };
        const auto shows = object.mesh >= 0 ? object.mesh : object.model;
        if (shows >= 0 && !models[std::size_t(shows)]) return wrong({ErrorCode::MissingInput, "model", "no model named " + map.assets[std::size_t(shows)] + " is defined"});
        if (object.mesh >= 0) {
            const auto& model = *models[std::size_t(object.mesh)];
            part.mesh = look;
            part.mesh->mesh = model.meshes.front();
            const auto& own = model.model->meshes.front().materials;
            for (std::size_t slot = 0; slot < own.size(); ++slot) part.mesh->materials[slot] = model.materials[own[slot]];
            if (auto error = wear(*part.mesh, part.materials)) return wrong(*error);
        }
        at.push_back(std::int32_t(out.size()));
        auto worn = object.model >= 0 ? std::exchange(part.materials, {}) : std::vector<std::string>{};
        out.push_back(std::move(part));
        if (object.model >= 0)
            if (auto error = addModel(out, at.back(), object.key, *models[std::size_t(object.model)], look, worn, true)) return wrong(*error);
    }
    return {};
}

Result<std::vector<Part>> Placement::partsOf(const Shown& shown) const {
    const auto& object = shown.object;
    std::vector<Part> out(1);
    auto& root = out[0];
    root.local = object.local;
    root.hidden = !object.visible;
    root.light = object.light;
    root.lens = object.camera;
    root.moves = false;
    root.location = shown.location;
    if (shown.content.empty()) return out;
    const auto where = shown.location + ": object \"" + object.name + "\"";
    if (const auto model = host_.model(shown.content)) {
        if (auto error = addModel(out, 0, {}, *model, {}, {}, !object.flat)) return Error{error->code, where, error->path + ": " + error->message};
    } else {
        const auto maps = host_.scenes();
        const auto map = std::find_if(maps.begin(), maps.end(), [&](const auto& m) { return m.key == shown.content; });
        if (map == maps.end() && (object.id == mapObject(shown.content) || !shown.only.empty())) {  // Only what a person did with it is left.
            warn(where + " stands for " + (shown.only.empty() ? "" : shown.only + " of ") + "the scene " + shown.content + ", which no module defines any more, so it is empty");
            return out;
        }
        if (map == maps.end()) return Error{ErrorCode::MissingInput, where + " engine.Visual.asset", "no model or scene named " + shown.content + " is defined"};
        if (auto error = addMap(out, shown, *map->scene)) return *error;
    }
    if (!shown.only.empty()) {
        // The object stands where the member stood, with everything below it.
        std::vector<Part> kept{std::move(out[0])};
        std::vector<std::int32_t> index(out.size(), -1);
        for (std::size_t i = 1; i < out.size(); ++i) {
            if (out[i].member == shown.only) {
                auto& to = kept[0];
                to.owner = out[i].owner;
                to.hidden = to.hidden || out[i].hidden;
                to.mesh = std::move(out[i].mesh);
                to.materials = std::move(out[i].materials);
                to.canvas = out[i].canvas;
                if (out[i].light) to.light = out[i].light;
                if (out[i].lens) to.lens = out[i].lens;
                to.components = std::move(out[i].components);
                index[i] = 0;
            } else if (out[i].parent > 0 && index[std::size_t(out[i].parent)] >= 0) {
                index[i] = std::int32_t(kept.size());
                out[i].parent = index[std::size_t(out[i].parent)];
                kept.push_back(std::move(out[i]));
            }
        }
        if (kept[0].owner.empty()) warn(where + " shows " + shown.only + " of " + shown.content + ", which is not there any more, so it is empty");
        out = std::move(kept);
    }
    if (object.flat) for (auto& part : out) if (part.mesh && !part.canvas) part.canvas = render::Canvas{0, shown.order};
    return out;
}

Status Placement::apply(Part& part, const Part& code, const MemberEdit& change, EditState& state) const {
    const auto gone = [&](std::string why) -> Status {
        state.state = EditState::State::Gone;
        state.why = std::move(why);
        return {};
    };
    const bool material = change.field.starts_with("material");
    const auto slot = change.field.size() > 9 ? std::string_view(change.field).substr(9) : std::string_view{};
    state.code = fieldOf(code, change.field, host_);
    // A field of a component that was added by hand has what the component starts with.
    if (!state.code && !material) state.code = fieldOf(part, change.field, host_);
    if (!state.code) return gone("it has no " + change.field);
    if (state.code->index() != change.edited.index()) return gone(change.field + " holds another kind of value now");
    if (!sameValue(*state.code, change.base) && !change.pinned) state.state = EditState::State::CodeChanged;
    if (!material) {
        try {
            setField(part, change.field, change.edited, host_);
        } catch (const std::invalid_argument& e) {
            return Error{ErrorCode::InvalidValue, change.field, e.what()};
        }
        return {};
    }
    const auto& key = std::get<std::string>(change.edited);
    if (!key.empty() && !host_.material(key)) return gone("no material named " + key + " is defined");
    auto worn = part.materials;
    if (slot.empty()) worn = {key};
    else {
        const std::size_t at = std::stoul(std::string(slot)), slots = std::max<std::size_t>(part.mesh->materials.size(), 1);
        if (at >= slots) return gone("its mesh has only " + std::to_string(slots) + " slots");
        if (worn.size() == 1) worn.resize(slots, std::string(worn[0]));
        worn.resize(std::max(worn.size(), at + 1));
        worn[at] = key;
    }
    part.materials = worn;
    return wear(*part.mesh, worn);
}

Status Placement::edit(std::vector<Part>& parts, const Shown& shown) {
    const auto& id = shown.object.id;
    std::vector<char> gone(parts.size());
    if (scene_) {
        const auto first = scene_->edits.lower_bound({id, {}});
        const bool any = first != scene_->edits.end() && first->first.first == id;
        const auto extracted = scene_->extracted.lower_bound({id, {}});
        const bool taken = extracted != scene_->extracted.end() && extracted->first.first == id;
        for (std::size_t i = 0; (any || taken) && i < parts.size(); ++i) {
            const MemberKey key{id, parts[i].owner};
            if (parts[i].owner.empty()) continue;
            if (scene_->extracted.contains(key)) gone[i] = 1, used_.insert(key);
            const auto edits = scene_->edits.find(key);
            if (edits == scene_->edits.end()) continue;
            const auto code = parts[i];
            const bool report = used_.insert(key).second;
            // Whether it has a component comes before what the component holds.
            const auto last = [&](const MemberEdit& e) { return e.field.starts_with("component:") && !std::holds_alternative<bool>(e.edited); };
            for (const bool second : {false, true})
                for (const auto& e : edits->second) {
                    if (last(e) != second) continue;
                    EditState state{id, shown.object.name, key.second, e.field, e.base, e.edited, {}, {}, code.location, {}};
                    if (e.field == "deleted") {
                        state.code = false;
                        gone[i] = std::get<bool>(e.edited);
                    } else if (auto error = apply(parts[i], code, e, state)) {
                        return Error{error->code, scene_->path + ": " + shown.object.name + "/" + key.second, error->path + ": " + error->message};
                    }
                    // Of a node with several meshes the first part speaks for all.
                    if (!report) continue;
                    const auto where = scene_->path + ": " + shown.object.name + "/" + key.second + ": ";
                    if (state.state == EditState::State::CodeChanged) warn(where + "its " + e.field + " was changed by hand and by its generator; the change by hand is used: " + valueText(e.edited) + ", not " +
                             valueText(*state.code) + " as in " + (code.location.empty() ? "the code" : code.location));
                    if (state.state == EditState::State::Gone) warn(where + state.why + "; what was changed there by hand stays in the file");
                    edits_.push_back(std::move(state));
                }
            if (parts[i].light) if (auto error = render::validate(*parts[i].light)) return Error{error->code, scene_->path + ": " + shown.object.name + "/" + key.second, error->path + ": " + error->message};
            if (parts[i].lens) if (auto error = render::validate(*parts[i].lens)) return Error{error->code, scene_->path + ": " + shown.object.name + "/" + key.second, error->path + ": " + error->message};
        }
    }
    // What hangs on something deleted goes with it.
    std::vector<std::int32_t> index(parts.size());
    std::vector<Part> kept;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        auto& part = parts[i];
        const auto parent = i ? std::size_t(part.parent) : 0;
        if (i && gone[parent]) gone[i] = 1;
        if (gone[i]) continue;
        index[i] = std::int32_t(kept.size());
        if (i) part.parent = index[parent];
        kept.push_back(std::move(part));
    }
    parts = std::move(kept);
    return {};
}

void Placement::hide(std::vector<Part>& parts) {
    for (std::size_t i = 0; i < parts.size(); ++i) {
        auto& part = parts[i];
        if (i && parts[std::size_t(part.parent)].hidden) part.hidden = true;
        if (!part.hidden) continue;
        if (part.mesh) part.mesh->layers = 0;
        part.light.reset();
    }
}

Result<std::vector<Part>> Placement::edited(const Shown& shown) {
    auto made = partsOf(shown);
    if (auto* parts = std::get_if<std::vector<Part>>(&made))
        if (auto error = edit(*parts, shown)) return *error;
    return made;
}
}
