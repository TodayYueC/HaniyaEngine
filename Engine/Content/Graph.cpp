#include <haniya/content/Evaluate.hpp>
#include <haniya/content/Levels.hpp>
#include <haniya/base/Digest.hpp>
#include <algorithm>
#include <cmath>
#include <atomic>
#include <set>
#include <thread>

namespace haniya::content {
namespace {
std::size_t bytesUsed(const ImageAsset& image) { return image.texture.bytes(); }
std::size_t bytesUsed(const ModelAsset& model) {
    std::size_t size = model.nodes.size() * sizeof(NodeAsset) + model.materials.size() * sizeof(MaterialAsset);
    for (const auto& image : model.images) size += bytesUsed(image);
    for (const auto& mesh : model.meshes) size += render::bytes(mesh.data);
    return size;
}
std::size_t bytesUsed(const ContourSet& profile) {
    std::size_t size = profile.rings.size() * sizeof(Contour);
    for (const auto& ring : profile.rings) size += ring.size() * sizeof(render::Vec2);
    return size;
}

std::size_t bytesUsed(const SoundAsset& sound) { return sound.samples.size() * sizeof(float); }
std::size_t bytesUsed(const FontAsset& font) { return font.bytes.size(); }
std::size_t bytesUsed(const SurfaceAsset&) { return sizeof(SurfaceAsset); }
std::size_t bytesUsed(const SceneAsset& scene) { return scene.objects.size() * sizeof(PlacedObject); }

base::AssetId identity(std::string_view scope, std::string_view key) {
    const auto hi = base::Hasher{}.text("generator").text(scope).text(key).value();
    const auto lo = base::Hasher{}.text("member").text(scope).text(key).value();
    return *base::AssetId::decode(base::hex(hi) + base::hex(lo | 1));
}
}

std::string_view valueKind(const Value& value) noexcept {
    if (std::holds_alternative<ImageAsset>(value)) return "image";
    if (std::holds_alternative<ModelAsset>(value)) return "model";
    if (std::holds_alternative<ContourSet>(value)) return "profile";
    if (std::holds_alternative<SoundAsset>(value)) return "sound";
    if (std::holds_alternative<FontAsset>(value)) return "font";
    if (std::holds_alternative<SurfaceAsset>(value)) return "material";
    if (std::holds_alternative<SceneAsset>(value)) return "scene";
    return "unknown";
}

std::string_view lifetimeName(Lifetime lifetime) noexcept {
    switch (lifetime) {
    case Lifetime::Static: return "static";
    case Lifetime::Load: return "load";
    case Lifetime::Dynamic: return "dynamic";
    }
    return "unknown";
}

base::AssetId deriveAssetId(base::ObjectId owner, std::span<const std::string_view> memberKey) {
    base::Hasher hi, lo;
    hi.text("generator/object").text(owner.text()).u64(memberKey.size());
    lo.text("member/object").text(owner.text()).u64(memberKey.size());
    for (auto seg : memberKey) {
        hi.text(seg);
        lo.text(seg);
    }
    return *base::AssetId::decode(base::hex(hi.value()) + base::hex(lo.value() | 1));
}

Status validate(const ContourSet& profile) {
    const std::size_t minPoints = profile.closed ? 3 : 2;
    for (std::size_t r = 0; r < profile.rings.size(); ++r) {
        const auto& ring = profile.rings[r];
        if (ring.size() < minPoints)
            return Error{ErrorCode::InvalidValue, "rings[" + std::to_string(r) + "]",
                         profile.closed ? "closed contour needs at least 3 points" : "open contour needs at least 2 points"};
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const auto p = ring[i];
            if (!std::isfinite(p.x) || !std::isfinite(p.y))
                return Error{ErrorCode::InvalidValue, "rings[" + std::to_string(r) + "][" + std::to_string(i) + "]",
                             "coordinates must be finite"};
        }
    }
    return {};
}

Status Registry::add(std::string name, Operator op) {
    if (name.empty() || !op.version || !op.evaluate)
        return Error{ErrorCode::InvalidValue, name, "expected named versioned operator"};
    if (op.maxInputs && *op.maxInputs < op.inputs)
        return Error{ErrorCode::InvalidValue, name, "maxInputs cannot be smaller than inputs"};
    if (!ops_.try_emplace(name, std::move(op)).second)
        return Error{ErrorCode::Conflict, name, "duplicate operator"};
    return {};
}

Status Product::publish(std::string key, Output& output) const {
    if (auto image = std::get_if<ImageAsset>(value.get())) return output.image(std::move(key), *image);
    if (auto model = std::get_if<ModelAsset>(value.get())) return output.model(std::move(key), *model);
    if (auto sound = std::get_if<SoundAsset>(value.get())) return output.sound(std::move(key), *sound);
    if (auto font = std::get_if<FontAsset>(value.get())) return output.font(std::move(key), *font);
    return Error{ErrorCode::Unsupported, std::move(key), "only image, model, sound and font products can be published to Output"};
}

void Graph::provide(std::span<const Packed> packed) {
    for (const auto& each : packed)
        if (each.value) provided_.emplace(each.node.key, &each);
}

void Graph::addLevels() {
    std::vector<Product*> todo;
    for (auto& [key, product] : products_)
        if (product.lifetime == Lifetime::Static && !product.internal && !product.drawn)
            if (const auto* model = std::get_if<ModelAsset>(product.value.get()); model && std::any_of(model->meshes.begin(), model->meshes.end(), [](const auto& m) { return wantsLevels(m.data); }))
                todo.push_back(&product);
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t i; (i = next++) < todo.size();)
            if (auto made = withLevels(std::get<ModelAsset>(*todo[i]->value))) todo[i]->drawn = std::make_shared<const Value>(std::move(*made));
    };
    std::vector<std::jthread> helpers;
    for (std::size_t i = 1; i < std::min<std::size_t>(std::thread::hardware_concurrency(), todo.size()); ++i) helpers.emplace_back(work);
    work();
}

Status Graph::update(const Registry& registry, std::span<const Node> nodes, std::uint64_t sessionSeed,
                     base::Tick tick, FileReader reader) {
    if (scope_.empty()) return Error{ErrorCode::InvalidValue, scope_, "expected scope"};
    std::map<std::string, const Node*> declarations;
    for (const auto& n : nodes) {
        if (n.key.empty() || n.key.size() > 256 || n.key.find('\0') != std::string::npos)
            return Error{ErrorCode::InvalidValue, n.location, "invalid member key"};
        if (!declarations.emplace(n.key, &n).second)
            return Error{ErrorCode::Conflict, n.location, "duplicate member " + n.key};
    }

    // Index previous products by recipe so renamed/reordered/duplicated nodes reuse immutable values.
    struct Made {
        std::shared_ptr<const Value> value;
        std::uint64_t fingerprint{};
        std::shared_ptr<const std::vector<Loss>> losses;
        std::shared_ptr<const Value> drawn;
    };
    std::map<std::uint64_t, Made> byRecipe;
    for (const auto& [k, product] : products_)
        byRecipe.try_emplace(product.recipe, Made{product.value, product.fingerprint, product.losses, product.drawn});
    std::map<std::string, Result<std::vector<std::uint8_t>>, std::less<>> files;  // Read once per update.

    const auto whereIs = [&](const Node& node) {
        return node.location.empty() ? scope_ + "/" + node.key : node.location + " " + node.key;
    };
    std::map<std::string, Product> next;
    std::set<const Value*> accounted;
    std::size_t cost = 0, evaluated = 0, cached = 0, used = 0;
    const auto count = [&](const std::shared_ptr<const Value>& value, const std::string& where) -> Status {
        if (!accounted.insert(value.get()).second) return {};
        const auto bytes = std::visit([](const auto& a) { return bytesUsed(a); }, *value);
        if (auto error = limit_.check(where, double(cost) + double(bytes))) return error;
        cost += bytes;
        return {};
    };
    std::array<std::size_t, 3> byLifetime{};
    const auto evaluate = [&](const Node& node) -> Status {
        const auto where = whereIs(node);
        if (const auto ready = provided_.find(node.key); ready != provided_.end()) {
            const auto& [about, fingerprint, value] = *ready->second;
            if (auto error = count(value, where)) return error;
            next.emplace(node.key, Product{identity(scope_, node.key), base::Hasher{}.text("packed").u64(fingerprint).value(), fingerprint, node.lifetime,
                                           node.location, value, node.memberPath, node.internal, nullptr});
            ++used;
            return {};
        }
        auto checked = prepare(registry, node, where, sessionSeed);
        if (auto* error = std::get_if<Error>(&checked)) return *error;
        auto& prepared = std::get<Prepared>(checked);
        if (auto error = readFiles(prepared, reader, files)) return error;

        const bool dynamic = node.lifetime == Lifetime::Dynamic;
        base::Hasher hash;
        hash.text(node.op).u64(prepared.op->version).u64(unsigned(node.lifetime)).u64(prepared.seed);
        if (dynamic) hash.u64(tick.value);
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
        std::vector<const Value*> inputs;
        inputs.reserve(node.inputs.size());
        for (std::size_t idx = 0; idx < node.inputs.size(); ++idx) {
            const auto& product = next.at(node.inputs[idx]);
            // Hash slot index + upstream fingerprint (not upstream node's key name) so renaming
            // or rewriting an upstream rule with identical output preserves downstream cache hits.
            hash.u64(idx).u64(product.fingerprint);
            inputs.push_back(product.value.get());
        }
        const auto recipe = hash.value();
        std::shared_ptr<const Value> value;
        std::uint64_t fingerprint = 0;
        std::shared_ptr<const std::vector<Loss>> losses;
        std::shared_ptr<const Value> drawn;
        const auto old = products_.find(node.key);
        if (old != products_.end() && old->second.recipe == recipe) {
            value = old->second.value;
            fingerprint = old->second.fingerprint;
            losses = old->second.losses;
            drawn = old->second.drawn;
            ++cached;
        } else if (auto hit = byRecipe.find(recipe); hit != byRecipe.end()) {
            value = hit->second.value;
            fingerprint = hit->second.fingerprint;
            losses = hit->second.losses;
            drawn = hit->second.drawn;
            ++cached;
        } else {
            auto made = content::evaluate(prepared, inputs, dynamic ? std::optional{tick} : std::nullopt, {limit_.bytes - cost, limit_.setting});
            if (auto* error = std::get_if<Error>(&made)) return *error;
            auto& [asset, reported] = std::get<Evaluated>(made);
            fingerprint = std::visit([](const auto& a) { return digest(a); }, asset);
            value = std::make_shared<const Value>(std::move(asset));
            if (!reported.empty()) losses = std::make_shared<const std::vector<Loss>>(std::move(reported));
            byRecipe.emplace(recipe, Made{value, fingerprint, losses, nullptr});
            ++evaluated;
            ++byLifetime[std::size_t(node.lifetime)];
        }
        if (auto error = count(value, where)) return error;
        next.emplace(node.key, Product{identity(scope_, node.key), recipe, fingerprint, node.lifetime,
                                       node.location, std::move(value), node.memberPath, node.internal, std::move(losses), std::move(drawn)});
        return {};
    };

    // Inputs first. An explicit stack lets chains be as long as memory allows.
    struct Visit {
        const Node* node;
        std::size_t input = 0;
    };
    std::set<std::string_view> open;
    std::vector<Visit> stack;
    for (const auto& [key, root] : declarations) {
        if (next.contains(key)) continue;
        stack.push_back({root});
        open.insert(root->key);
        while (!stack.empty()) {
            const auto& node = *stack.back().node;
            if (stack.back().input == node.inputs.size() || provided_.contains(node.key)) {
                if (auto error = evaluate(node)) return error;
                open.erase(node.key);
                stack.pop_back();
                continue;
            }
            const auto& name = node.inputs[stack.back().input++];
            const auto input = declarations.find(name);
            if (input == declarations.end())
                return Error{ErrorCode::Undeclared, whereIs(node), "missing input " + name};
            if (input->second->lifetime > node.lifetime)
                return Error{ErrorCode::Undeclared, whereIs(node), "input " + name + " requires a later lifetime"};
            if (next.contains(name)) continue;
            if (!open.insert(input->second->key).second) {
                std::string cycle;
                auto from = std::find_if(stack.begin(), stack.end(), [&](const Visit& v) { return v.node->key == name; });
                for (; from != stack.end(); ++from) cycle += from->node->key + " -> ";
                return Error{ErrorCode::Cycle, whereIs(node), cycle + name};
            }
            stack.push_back({input->second});
        }
    }
    products_.swap(next);
    used_ = used;
    evaluated_ = evaluated;
    cached_ = cached;
    evaluatedByLifetime_ = byLifetime;
    return {};
}
}
