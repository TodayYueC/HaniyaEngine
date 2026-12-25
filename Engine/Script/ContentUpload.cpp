// What content becomes for a running game: resources to draw with, fonts and sounds.
#include "Internal.hpp"
#include "Scenes.hpp"
#include <haniya/content/Evaluate.hpp>
#include <haniya/content/Parallel.hpp>
#include <set>

namespace haniya::script {
// Generated content ends up as render resources, so it shares their limit.
content::ByteLimit contentLimit(const Instance& inst) {
    const auto* resources = inst.host->services.resources;
    return {resources ? std::size_t(resources->limits().bytes) : std::size_t(1) << 30, "limits.resourceMemoryMiB"};
}

namespace {
template<class Tag>
std::uint64_t packKey(render::Handle<Tag> h) noexcept {
    return (std::uint64_t(h.generation) << 32) | h.slot;
}

// Calls each(key, asset) for the products of one type that `previous` does not have.
template<class T, class Each>
void changed(const Instance& inst, const Instance* previous, Each&& each) {
    if (!inst.contentGraph) return;
    const auto* before = previous && previous->contentGraph ? &previous->contentGraph->products() : nullptr;
    for (const auto& [key, product] : inst.contentGraph->products()) {
        const auto* asset = product.internal ? nullptr : std::get_if<T>(product.value.get());
        if (!asset) continue;
        if (before)
            if (const auto it = before->find(key); it != before->end() && it->second.value == product.value) continue;
        each(key, std::shared_ptr<const T>(product.value, asset));
    }
}
}  // namespace

Result<std::function<void()>> prepareFont(Host::Impl& host, const std::string& key, const content::FontAsset& font, std::uint64_t fingerprint) {
    if (const auto it = host.fonts.find(key); it != host.fonts.end() && it->second == fingerprint) return std::function<void()>([] {});
    auto ready = host.services.prepareFont(key, font);
    if (auto* err = std::get_if<Error>(&ready)) return *err;
    return std::function<void()>([&host, key, fingerprint, publish = std::get<0>(std::move(ready))] {
        publish();
        host.fonts[key] = fingerprint;
    });
}

Result<std::vector<std::function<void()>>> prepareFonts(const Instance& inst, const Instance* previous) {
    std::vector<std::function<void()>> publish;
    Status failed;
    changed<content::FontAsset>(inst, previous, [&](const std::string& key, const auto& font) {
        if (failed || !inst.host->services.prepareFont) return;
        auto ready = prepareFont(*inst.host, key, *font, inst.contentGraph->products().at(key).fingerprint);
        if (auto* err = std::get_if<Error>(&ready)) failed = *err;
        else publish.push_back(std::get<std::function<void()>>(std::move(ready)));
    });
    if (failed) return *failed;
    return publish;
}

void publishSounds(const Instance& inst, const Instance* previous) {
    if (inst.host->services.addSound)
        changed<content::SoundAsset>(inst, previous, inst.host->services.addSound);
}

void tellLosses(const Instance& inst, const content::Product& product) {
    if (!product.losses || !inst.host->services.warn) return;
    for (const auto& loss : *product.losses) inst.host->services.warn(loss.where + ": " + loss.what);
}

void tellLosses(const Instance& inst, const Instance* previous) {
    if (!inst.contentGraph) return;
    const auto had = [&](const std::string& key, const content::Product& product) {
        if (!previous || !previous->contentGraph) return false;
        const auto& before = previous->contentGraph->products();
        const auto it = before.find(key);
        return it != before.end() && it->second.value == product.value;
    };
    for (const auto& [key, product] : inst.contentGraph->products())
        if (!had(key, product)) tellLosses(inst, product);
}

Result<ReadyAsset> readyAsset(const content::Product& product) {
    ReadyAsset out;
    const auto take = [&](const auto& data, auto& to) -> Status {
        auto checked = render::checked(std::shared_ptr<const std::decay_t<decltype(data)>>(product.shown(), &data));  // Keeps the product.
        if (auto* err = std::get_if<Error>(&checked)) return *err;
        to.push_back(std::get<0>(std::move(checked)));
        return {};
    };
    if (const auto* model = std::get_if<content::ModelAsset>(product.shown().get())) {
        if (auto err = content::validate(*model)) return *err;
        for (const auto& image : model->images) if (auto err = take(image.texture, out.textures)) return *err;
        for (const auto& mesh : model->meshes) if (auto err = take(mesh.data, out.meshes)) return *err;
    } else if (const auto* image = std::get_if<content::ImageAsset>(product.value.get())) {
        if (auto err = take(image->texture, out.textures)) return *err;
    }
    return out;
}

namespace {
// What scripts changed on a material stays until its description changes.
Status uploadSurface(Instance& inst, render::Resources::Transaction& tx, const std::string& key, const content::Product& product, const content::SurfaceAsset& surface, const Instance* replaced) {
    auto data = surface.data;
    for (const auto& t : surface.textures) {
        const auto image = inst.uploadedAssets.find(t.image);
        if (image == inst.uploadedAssets.end() || image->second.textures.empty()) return Error{ErrorCode::MissingInput, key + "." + t.name, "no image named " + t.image + " is defined"};
        (t.ofShader ? data.textures[t.name].texture : data.texture(*content::materialTexture(t.name))) = image->second.textures.front();
    }
    auto& asset = inst.uploadedAssets[key];
    asset.key = key;
    if (replaced) {
        const auto before = replaced->uploadedAssets.find(key);
        if (before != replaced->uploadedAssets.end() && before->second.materials.size() == 1 && inst.host->services.resources->material(before->second.materials[0])) {
            asset.materials = before->second.materials;
            if (replaced->contentGraph->products().at(key).value == product.value) return {};
            return tx.replace(asset.materials[0], std::move(data));
        }
    }
    auto made = tx.material(std::move(data), key);
    if (auto* err = std::get_if<Error>(&made)) return *err;
    asset.materials.push_back(std::get<render::MaterialHandle>(made));
    return {};
}

// The resource of `before` in this place with the new data, or a new one.
template<class Handle, class Data, class Make>
Status put(render::Resources::Transaction& tx, const std::vector<Handle>* before, std::vector<Handle>& to, bool same, Data data, const Make& make) {
    const auto i = to.size();
    if (before && i < before->size()) {
        if (!same)
            if (auto err = tx.replace((*before)[i], std::move(data))) return err;
        to.push_back((*before)[i]);
        return {};
    }
    auto made = make(std::move(data));
    if (auto* err = std::get_if<Error>(&made)) return *err;
    to.push_back(std::get<Handle>(made));
    return {};
}
}  // namespace

Status uploadAsset(Instance& inst, render::Resources::Transaction& tx, const std::string& key, const content::Product& product, ReadyAsset ready, const Instance* replaced) {
    if (const auto* surface = std::get_if<content::SurfaceAsset>(product.value.get())) return uploadSurface(inst, tx, key, product, *surface, replaced);
    const auto& res = *inst.host->services.resources;
    const UploadedAsset* prev = nullptr;
    if (replaced)
        if (const auto it = replaced->uploadedAssets.find(key); it != replaced->uploadedAssets.end()) prev = &it->second;
    UploadedAsset asset;
    asset.key = key;
    const std::string prefix = key.empty() ? key : key + "/";
    const auto* model = std::get_if<content::ModelAsset>(product.shown().get());
    for (std::size_t i = 0; i < ready.textures.size(); ++i) {
        const auto* before = prev && i < prev->textures.size() ? res.texture(prev->textures[i]) : nullptr;
        const bool equal = before && (before == ready.textures[i].data.get() || *before == *ready.textures[i].data);
        if (auto err = put(tx, before ? &prev->textures : nullptr, asset.textures, equal, std::move(ready.textures[i]),
                           [&](render::CheckedTexture data) { return tx.texture(std::move(data), model ? prefix + "image/" + std::to_string(i) : key); }))
            return err;
    }
    for (std::size_t i = 0; model && i < model->materials.size(); ++i) {
        auto data = content::bound(model->materials[i], asset.textures);
        const auto* before = prev && i < prev->materials.size() ? res.material(prev->materials[i]) : nullptr;
        const bool equal = before && *before == data;
        if (auto err = put(tx, before ? &prev->materials : nullptr, asset.materials, equal, std::move(data),
                           [&](render::MaterialData made) { return tx.material(std::move(made), prefix + model->materials[i].key); }))
            return err;
    }
    for (std::size_t i = 0; i < ready.meshes.size(); ++i) {
        const auto* before = prev && i < prev->meshes.size() ? res.mesh(prev->meshes[i]) : nullptr;
        const bool equal = before && (before == ready.meshes[i].data.get() || *before == *ready.meshes[i].data);
        if (auto err = put(tx, before ? &prev->meshes : nullptr, asset.meshes, equal, std::move(ready.meshes[i]),
                           [&](render::CheckedMesh data) { return tx.mesh(std::move(data), !key.empty() && model->meshes.size() == 1 ? key : prefix + model->meshes[i].key); }))
            return err;
    }
    inst.uploadedAssets[key] = std::move(asset);
    return {};
}

namespace {
Error givenUp() { return {ErrorCode::Expired, "script", "the game was given up while it opened"}; }
// What the build made of the nodes in `indices`, read by all processor cores; what `replaced` has is taken from there.
Result<std::map<std::string, content::Product>> readPacked(const Instance& inst, const std::vector<std::size_t>& indices, const Instance* replaced) {
    const auto& host = *inst.host;
    std::map<std::string, content::Product> out;
    std::vector<std::pair<const content::Packed*, content::Product*>> missing;
    for (const auto i : indices) {
        const auto& node = inst.contentNodes[i];
        const auto packed = i < inst.packedNodes ? host.packedByKey.find(node.key) : host.packedByKey.end();
        if (packed == host.packedByKey.end() || !packed->second->made) continue;
        auto& product = out.emplace(node.key, content::packedProduct(inst.entry, node, packed->second->fingerprint, nullptr)).first->second;
        if (replaced && replaced->contentGraph) {
            const auto& before = replaced->contentGraph->products();
            if (const auto it = before.find(node.key); it != before.end() && it->second.recipe == product.recipe) product.value = it->second.value;
        }
        if (!product.value) missing.emplace_back(packed->second, &product);
    }
    std::vector<Status> failed(missing.size());
    auto* opening = host.services.opening.get();
    if (opening) opening->all += missing.size();
    content::inParallel(missing.size(), [&](std::size_t i) {
        if (opening && opening->stop) {
            failed[i] = givenUp();
            return;
        }
        auto value = host.services.readPacked(*missing[i].first);
        if (auto* err = std::get_if<Error>(&value)) failed[i] = std::move(*err);
        else missing[i].second->value = std::get<0>(std::move(value));
        if (opening) ++opening->there;
    });
    for (auto& err : failed) if (err) return *err;
    return out;
}
// Pixels and vertices that modules gave are in the products now. What can be unloaded is made from them again.
void dropSources(Instance& inst) {
    std::vector<std::string> again;
    for (const auto& node : inst.contentNodes) if (node.onDemand) again.push_back(node.key);
    std::vector<bool> stays(inst.contentNodes.size());
    for (const auto i : madeOf(inst, again)) stays[i] = true;
    for (std::size_t i = 0; i < stays.size(); ++i)
        if (auto& node = inst.contentNodes[i]; !stays[i]) node.arrays = {}, node.blobs = {}, node.rings = {};
}
}  // namespace

Status evaluateAndUploadContent(Instance& inst, render::Resources::Transaction* tx, const Instance* replaced) {
    if (inst.contentNodes.empty()) return {};
    const auto& services = inst.host->services;
    auto roots = startRoots(inst);
    roots.insert(roots.end(), inst.asked.begin(), inst.asked.end());
    for (auto& scene : sceneRoots(*inst.host, false)) roots.push_back(std::move(scene));
    const auto indices = madeOf(inst, roots);
    std::set<std::string_view> wanted;
    for (const auto i : indices) if (!inst.contentNodes[i].internal) wanted.insert(inst.contentNodes[i].key);

    inst.contentGraph = std::make_unique<content::Graph>(inst.entry, contentLimit(inst));
    if (replaced && replaced->contentGraph) inst.contentGraph->reuse(*replaced->contentGraph);
    auto packed = readPacked(inst, indices, replaced);
    if (auto* err = std::get_if<Error>(&packed)) return *err;
    std::function<Status()> each;
    if (auto* opening = services.opening.get()) {
        opening->all += indices.size() - std::get<0>(packed).size();
        each = [opening]() -> Status {
            if (opening->stop) return givenUp();
            ++opening->there;
            return {};
        };
    }
    inst.contentGraph->provide(std::get<0>(std::move(packed)));
    if (auto err = inst.contentGraph->update(inst.host->registry, inst.contentNodes, inst.host->sessionSeed, inst.host->simulation->tick(), services.readFile,
                                             [&](const content::Node& node) { return wanted.contains(node.key); }, each))
        return err;
    dropSources(inst);
    if (!tx) return {};
    if (services.levels) inst.contentGraph->addLevels();

    std::vector<const std::pair<const std::string, content::Product>*> shown;
    for (const auto& each : inst.contentGraph->products()) if (!each.second.internal) shown.push_back(&each);
    std::vector<Result<ReadyAsset>> ready(shown.size());
    content::inParallel(shown.size(), [&](std::size_t i) { ready[i] = readyAsset(shown[i]->second); });
    for (const bool surfaces : {false, true})
        for (std::size_t i = 0; i < shown.size(); ++i) {
            const auto& [key, product] = *shown[i];
            if (std::holds_alternative<content::SurfaceAsset>(*product.value) != surfaces) continue;
            if (auto* err = std::get_if<Error>(&ready[i])) return *err;
            if (auto err = uploadAsset(inst, *tx, key, product, std::get<ReadyAsset>(std::move(ready[i])), replaced)) return err;
        }
    return {};
}

void releaseUnusedAssets(render::Resources& res, const std::map<std::string, UploadedAsset>& oldAssets,
                         const std::map<std::string, UploadedAsset>& newAssets) {
    std::set<std::uint64_t> keptMeshes, keptMaterials, keptTextures;
    for (const auto& [k, a] : newAssets) {
        (void)k;
        for (auto h : a.meshes) keptMeshes.insert(packKey(h));
        for (auto h : a.materials) keptMaterials.insert(packKey(h));
        for (auto h : a.textures) keptTextures.insert(packKey(h));
    }
    // Entities and script materials may still use them; the sweep frees each one after its last use.
    auto tx = res.begin();
    for (const auto& [k, a] : oldAssets) {
        for (auto h : a.meshes) if (!keptMeshes.contains(packKey(h))) (void)tx.release(h);
        for (auto h : a.materials) if (!keptMaterials.contains(packKey(h))) (void)tx.release(h);
        for (auto h : a.textures) if (!keptTextures.contains(packKey(h))) (void)tx.release(h);
    }
    (void)tx.commit();
}

}  // namespace haniya::script
