#include <haniya/content/Content.hpp>
#include <algorithm>
#include <cmath>
#include <set>

namespace haniya::content {
namespace {
Status prefixed(Status status, const std::string& prefix) {
    if (status) status->path = prefix + status->path;
    return status;
}
Error invalid(std::string path, std::string message) { return {ErrorCode::InvalidValue, std::move(path), std::move(message)}; }
}

std::string_view usageName(Usage usage) noexcept {
    switch (usage) {
    case Usage::Color: return "color";
    case Usage::Data: return "data";
    case Usage::Normal: return "normal";
    }
    return "unknown";
}

std::optional<render::MaterialTexture> materialTexture(std::string_view role) noexcept {
    static constexpr std::string_view names[render::materialTextureCount] = {
        "baseColor", "normal", "metallicRoughness", "occlusion", "emissive",
        "specular", "specularColor", "clearcoat", "clearcoatRoughness", "clearcoatNormal",
        "sheenColor", "sheenRoughness", "anisotropy", "iridescence", "iridescenceThickness"};
    const auto it = std::find(std::begin(names), std::end(names), role);
    if (it == std::end(names)) return {};
    return render::MaterialTexture(it - std::begin(names));
}

Status validate(const ImageAsset& image) {
    if (usageName(image.usage) == "unknown") return invalid("usage", "unknown image usage");
    if (image.texture.append.previous) return invalid("texture", "content cannot reference a live atlas");
    if (image.texture.srgb != (image.usage == Usage::Color && render::supportsSrgb(image.texture)))
        return invalid("texture.srgb", "only color images are sRGB; data and normal images are linear");
    return render::validate(image.texture);
}

Status validate(const ModelAsset& model) {
    const bool drawable = !model.meshes.empty() || std::any_of(model.nodes.begin(), model.nodes.end(), [](const NodeAsset& n) { return n.object.has_value(); });
    if (!drawable) return invalid("nodes", "expected a drawable hierarchy");
    std::set<std::string> keys;
    auto key = [&](const std::string& k, const std::string& where) -> Status {
        if (k.empty()) return invalid(where, "empty key");
        if (!keys.insert(k).second) return Error{ErrorCode::Conflict, where, "duplicate key " + k};
        return {};
    };
    if (!(model.facts.scale > 0) || !std::isfinite(model.facts.scale)) return invalid("facts.scale", "scale must be positive");
    for (std::size_t i = 0; i < model.images.size(); ++i)
        if (auto error = prefixed(validate(model.images[i]), "images/" + std::to_string(i) + "/")) return error;
    for (std::size_t i = 0; i < model.materials.size(); ++i) {
        const auto& material = model.materials[i];
        const auto where = "materials/" + std::to_string(i);
        if (auto error = key(material.key, where)) return error;
        if (auto error = prefixed(render::validate(material.data), where + "/")) return error;
        for (std::size_t t = 0; t < render::materialTextureCount; ++t)
            if (material.data.texture(render::MaterialTexture(t)))
                return invalid(where, "content must reference images by slot, not live handles");
        std::set<std::pair<bool, std::string>> roles;
        for (const auto& slot : material.textures) {
            if (slot.image >= model.images.size())
                return Error{ErrorCode::OutOfRange, where + "/" + slot.role, "image " + std::to_string(slot.image) + " does not exist"};
            if (!slot.ofShader && !materialTexture(slot.role)) return invalid(where + "/" + slot.role, "unknown texture role");
            if (!roles.emplace(slot.ofShader, slot.role).second || slot.usage != model.images[slot.image].usage)
                return invalid(where + "/" + slot.role, "invalid or duplicate texture binding");
        }
    }
    for (std::size_t i = 0; i < model.meshes.size(); ++i) {
        const auto& mesh = model.meshes[i];
        const auto where = "meshes/" + std::to_string(i);
        if (auto error = key(mesh.key, where)) return error;
        if (auto error = prefixed(render::validate(mesh.data), where + "/")) return error;
        for (const auto& bind : mesh.data.skin.binds)
            if (bind.joint >= model.rig.joints.size()) return Error{ErrorCode::OutOfRange, where + "/skin", "there is no joint " + std::to_string(bind.joint)};
        for (const auto& morph : mesh.data.morphs)
            if (morph.channel >= model.rig.morphs.size()) return Error{ErrorCode::OutOfRange, where + "/morphs", "there is no shape " + std::to_string(morph.channel)};
        std::uint64_t slots = 1;
        for (const auto& sub : mesh.data.submeshes) slots = std::max(slots, std::uint64_t(sub.slot) + 1);
        if (mesh.materials.size() < slots)
            return invalid(where + "/materials", "has " + std::to_string(mesh.materials.size()) + " entries for " + std::to_string(slots) + " slots");
        for (const auto index : mesh.materials)
            if (index >= model.materials.size())
                return Error{ErrorCode::OutOfRange, where + "/materials", "material " + std::to_string(index) + " does not exist"};
    }
    if (auto error = validate(model.rig)) return error;
    for (std::size_t i = 0; i < model.clips.size(); ++i)
        if (auto error = prefixed(validate(model.clips[i], model.rig), "clips/" + std::to_string(i) + "/")) return error;
    for (std::size_t i = 0; i < model.nodes.size(); ++i) {
        const auto& node = model.nodes[i];
        const auto where = "nodes/" + std::to_string(i);
        if (auto error = key(node.key, where)) return error;
        if (node.parent >= std::int32_t(i) || node.parent < -1)
            return invalid(where + "/parent", "parents must come before their children");
        if (!node.local.finite()) return invalid(where + "/local", "transform is not finite");
        for (const auto mesh : node.meshes)
            if (mesh >= model.meshes.size()) return Error{ErrorCode::OutOfRange, where + "/meshes", "mesh " + std::to_string(mesh) + " does not exist"};
        if (node.joint < -1 || node.joint >= std::int32_t(model.rig.joints.size())) return Error{ErrorCode::OutOfRange, where + "/joint", "there is no joint " + std::to_string(node.joint)};
        if (!node.object) continue;
        if (auto error = prefixed(validate(*node.object), where + "/")) return error;
        for (const auto& c : node.object->components)
            for (const auto& [field, value] : c.fields)
                if (const auto* member = std::get_if<SceneMember>(&value); member && !member->key.empty() &&
                    std::none_of(model.nodes.begin(), model.nodes.end(), [&](const NodeAsset& n) { return n.key == member->key; }))
                    return Error{ErrorCode::MissingInput, where + "/" + c.name + "/" + field, "no node of the model is named " + member->key};
    }
    return {};
}

Status validate(const SoundAsset& sound) {
    if (!sound.channels) return invalid("channels", "expected at least one channel");
    if (!sound.sampleRate) return invalid("sampleRate", "expected at least 1 Hz");
    if (!sound.frames || sound.frames > sound.samples.size() || sound.samples.size() != sound.frames * sound.channels)
        return invalid("samples", "expected frames x channels samples");
    if (!std::isfinite(sound.seconds) || std::abs(sound.seconds - double(sound.frames) / sound.sampleRate) > 1e-9)
        return invalid("seconds", "does not match frames / sampleRate");
    for (std::size_t i = 0; i < sound.samples.size(); ++i)
        if (!std::isfinite(sound.samples[i])) return invalid("samples/" + std::to_string(i), "sample is not finite");
    if (sound.loop && (sound.loop->first > sound.loop->second || sound.loop->second >= sound.frames))
        return Error{ErrorCode::OutOfRange, "loop", "loop is outside the frames"};
    return {};
}

Status validate(const FontAsset& font) {
    if (font.bytes.empty()) return invalid("bytes", "font has no data");
    if (font.face >= font.faces)
        return Error{ErrorCode::OutOfRange, "face", "face " + std::to_string(font.face) + " of a file with " + std::to_string(font.faces)};
    return {};
}

Status normalize(ModelAsset& model, float scale, std::string_view origin) {
    if (auto error = validate(model)) return error;
    if (!(scale > 0) || !std::isfinite(scale)) return invalid("scale", "expected positive scale");
    if (origin != "source" && origin != "center" && origin != "bottom")
        return invalid("origin", "expected source, center or bottom");
    base::Affine root;
    for (auto& axis : root.axis) axis = axis * scale;
    std::vector<base::Affine> world;
    world.reserve(model.nodes.size());
    render::Bounds bounds{};
    bool first = true;
    for (const auto& node : model.nodes) {
        auto transform = (node.parent < 0 ? root : world[node.parent]) * node.local;
        if (!transform.finite()) return invalid(node.key, "non-finite world transform");
        world.push_back(transform);
        for (auto index : node.meshes) {
            const auto& mesh = model.meshes[index].data;
            for (std::uint32_t v = 0, count = render::vertexCount(mesh); v < count; ++v) {
                const auto p = transform.point(render::vertexPosition(mesh, v));
                if (!base::finite(p)) return invalid(node.key, "non-finite transformed position");
                if (first) bounds = {p, p};
                first = false;
                auto& a = bounds.low;
                auto& b = bounds.high;
                a = {std::min(a.x,p.x), std::min(a.y,p.y), std::min(a.z,p.z)};
                b = {std::max(b.x,p.x), std::max(b.y,p.y), std::max(b.z,p.z)};
            }
        }
    }
    if (first && !model.meshes.empty()) return invalid("nodes", "no node draws a mesh");
    base::Vec3 offset{};
    if (origin != "source") offset = -(bounds.low * .5f + bounds.high * .5f);
    if (origin == "bottom") offset.y = -bounds.low.y;
    for (std::size_t i = 0; i < model.nodes.size(); ++i) {
        auto& node = model.nodes[i];
        node.mirrored = world[i].determinant() < 0;
        if (node.parent < 0) {
            node.local = world[i];
            node.local.origin = node.local.origin + offset;
        }
    }
    root.origin = offset;
    model.rig.base = root * model.rig.base;
    model.facts.scale = scale;
    model.facts.origin = origin;
    model.facts.offset = offset;
    model.facts.bounds = {bounds.low + offset, bounds.high + offset};
    return {};
}

Status Collector::claim(const std::string& key) {
    if (key.empty()) return invalid({}, "empty asset key");
    if (images.contains(key) || models.contains(key) || sounds.contains(key) || fonts.contains(key))
        return Error{ErrorCode::Conflict, key, "asset key already used"};
    return {};
}

Status Collector::image(std::string key, ImageAsset asset) {
    if (auto error = claim(key)) return error;
    if (auto error = prefixed(validate(asset), key + "#")) return error;
    images.emplace(std::move(key), std::move(asset));
    return {};
}

Status Collector::model(std::string key, ModelAsset asset) {
    if (auto error = claim(key)) return error;
    if (auto error = prefixed(validate(asset), key + "#")) return error;
    models.emplace(std::move(key), std::move(asset));
    return {};
}

Status Collector::sound(std::string key, SoundAsset asset) {
    if (auto error = claim(key)) return error;
    if (auto error = prefixed(validate(asset), key + "#")) return error;
    sounds.emplace(std::move(key), std::move(asset));
    return {};
}

Status Collector::font(std::string key, FontAsset asset) {
    if (auto error = claim(key)) return error;
    if (auto error = prefixed(validate(asset), key + "#")) return error;
    fonts.emplace(std::move(key), std::move(asset));
    return {};
}

void Collector::loss(Loss loss) { losses.push_back(std::move(loss)); }

void Collector::dependency(std::string path) {
    const auto it = std::lower_bound(dependencies.begin(), dependencies.end(), path);
    if (it == dependencies.end() || *it != path) dependencies.insert(it, std::move(path));
}

render::MaterialData bound(const MaterialAsset& material, std::span<const render::TextureHandle> textures) {
    auto data = material.data;
    for (const auto& slot : material.textures) {
        if (slot.ofShader) data.textures[slot.role].texture = textures[slot.image];
        else data.texture(*materialTexture(slot.role)) = textures[slot.image];
    }
    return data;
}

Result<Uploaded> upload(const ModelAsset& model, render::Resources::Transaction& tx, const std::string& name) {
    if (auto error = validate(model)) return *error;
    const auto prefix = name.empty() ? name : name + "/";
    Uploaded result;
    for (std::size_t i = 0; i < model.images.size(); ++i) {
        auto handle = tx.texture(model.images[i].texture, prefix + "image/" + std::to_string(i));
        if (auto* error = std::get_if<Error>(&handle)) return *error;
        result.textures.push_back(std::get<render::TextureHandle>(handle));
    }
    for (const auto& material : model.materials) {
        auto handle = tx.material(bound(material, result.textures), prefix + material.key);
        if (auto* error = std::get_if<Error>(&handle)) return *error;
        result.materials.push_back(std::get<render::MaterialHandle>(handle));
    }
    for (const auto& mesh : model.meshes) {
        auto handle = tx.mesh(mesh.data, !name.empty() && model.meshes.size() == 1 ? name : prefix + mesh.key);
        if (auto* error = std::get_if<Error>(&handle)) return *error;
        result.meshes.push_back(std::get<render::MeshHandle>(handle));
    }
    return result;
}

}
