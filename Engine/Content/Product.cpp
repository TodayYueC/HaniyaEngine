// Making one product from its node, for a whole graph or by itself in the background.
#include <haniya/content/Evaluate.hpp>
#include <haniya/base/Digest.hpp>

namespace haniya::content {
namespace {
std::size_t bytesUsed(const ImageAsset& image) { return image.texture.bytes(); }
std::size_t bytesUsed(const ModelAsset& model) {
    std::size_t size = model.nodes.size() * sizeof(NodeAsset) + model.materials.size() * sizeof(MaterialAsset);
    for (const auto& image : model.images) size += bytesUsed(image);
    for (const auto& mesh : model.meshes) size += render::bytes(mesh.data);
    for (const auto& clip : model.clips)
        for (const auto& track : clip.tracks) size += (track.times.size() + track.values.size()) * sizeof(float);
    return size;
}
std::size_t bytesUsed(const ContourSet& profile) {
    std::size_t size = profile.rings.size() * sizeof(Contour);
    for (const auto& ring : profile.rings) size += ring.size() * sizeof(render::Vec2);
    return size;
}

std::size_t bytesUsed(const SoundAsset& sound) { return sound.samples.size() * sizeof(float); }
std::size_t bytesUsed(const FontAsset& font) { return font.bytes.size(); }
std::size_t bytesUsed(const DataAsset& data) { return data.bytes.size(); }
std::size_t bytesUsed(const SurfaceAsset&) { return sizeof(SurfaceAsset); }
std::size_t bytesUsed(const SceneAsset& scene) { return scene.objects.size() * sizeof(PlacedObject); }
std::size_t bytesUsed(const SceneFile& scene) { return scene.objects.size() * sizeof(FileObject); }

base::AssetId identity(std::string_view scope, std::string_view key) {
    const auto hi = base::Hasher{}.text("generator").text(scope).text(key).value();
    const auto lo = base::Hasher{}.text("member").text(scope).text(key).value();
    return *base::AssetId::decode(base::hex(hi) + base::hex(lo | 1));
}
}  // namespace

std::size_t bytesUsed(const Value& value) noexcept { return std::visit([](const auto& a) { return bytesUsed(a); }, value); }
std::string whereIs(const std::string& scope, const Node& node) { return node.location.empty() ? scope + "/" + node.key : node.location + " " + node.key; }

Product packedProduct(const std::string& scope, const Node& node, std::uint64_t fingerprint, std::shared_ptr<const Value> value) {
    return {identity(scope, node.key), base::Hasher{}.text("packed").u64(fingerprint).value(), fingerprint, node.lifetime, node.location, std::move(value), node.memberPath, node.internal, nullptr};
}

Result<Product> makeProduct(const Making& making, const Node& node, std::span<const Product* const> inputs, const Known& known, Files& files, ByteLimit limit) {
    const auto where = whereIs(making.scope, node);
    auto checked = prepare(making.registry, node, where, making.sessionSeed);
    if (auto* error = std::get_if<Error>(&checked)) return *error;
    auto& prepared = std::get<Prepared>(checked);
    if (auto error = readFiles(prepared, making.reader, files)) return *error;

    const bool dynamic = node.lifetime == Lifetime::Dynamic;
    base::Hasher hash;
    hash.text(node.op).u64(prepared.op->version).u64(unsigned(node.lifetime)).u64(prepared.seed);
    if (dynamic) hash.u64(making.tick.value);
    for (const auto& [name, value] : prepared.params) hash.text(name).f64(value);
    for (const auto& [name, value] : prepared.options) hash.text("opt:" + name).text(value);
    for (const auto& [name, values] : prepared.arrays) {
        hash.text("arr:" + name).u64(values.size());
        for (double v : values) hash.f64(v);
    }
    for (const auto& [name, bytes] : node.blobs) {
        hash.text("blob:" + name).u64(bytes.size());
        if (!bytes.empty()) hash.text({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    }
    for (const auto& [path, content] : prepared.files) {
        const auto* bytes = std::get_if<0>(content);
        hash.text("file:" + path).u64(bytes ? bytes->size() : UINT64_MAX);
        if (bytes && !bytes->empty()) hash.text({reinterpret_cast<const char*>(bytes->data()), bytes->size()});
    }
    for (const auto& ring : node.rings) {
        hash.u64(ring.size());
        for (auto point : ring) hash.f32(point.x).f32(point.y);
    }
    std::vector<const Value*> values;
    values.reserve(inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        // Hash slot index + upstream fingerprint (not upstream node's key name) so renaming
        // or rewriting an upstream rule with identical output preserves downstream cache hits.
        hash.u64(i).u64(inputs[i]->fingerprint);
        values.push_back(inputs[i]->value.get());
    }
    Product out{identity(making.scope, node.key), hash.value(), 0, node.lifetime, node.location, nullptr, node.memberPath, node.internal, nullptr};
    if (const auto* before = known ? known(out.recipe) : nullptr) {
        out.value = before->value, out.fingerprint = before->fingerprint, out.losses = before->losses, out.drawn = before->drawn;
        return out;
    }
    auto made = evaluate(prepared, values, dynamic ? std::optional{making.tick} : std::nullopt, limit);
    if (auto* error = std::get_if<Error>(&made)) return *error;
    auto& [asset, reported] = std::get<Evaluated>(made);
    out.fingerprint = std::visit([](const auto& a) { return digest(a); }, asset);
    out.value = std::make_shared<const Value>(std::move(asset));
    if (!reported.empty()) out.losses = std::make_shared<const std::vector<Loss>>(std::move(reported));
    out.fresh = true;
    return out;
}
}
