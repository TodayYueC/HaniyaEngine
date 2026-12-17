#include <haniya/content/Graph.hpp>
#include <haniya/base/Digest.hpp>
#include <algorithm>
#include <cmath>

namespace haniya::content {
Status Registry::add(std::string name, Operator op) {
    if (name.empty() || !op.version || !op.evaluate)
        return Error{ErrorCode::InvalidValue, name, "expected named versioned operator"};
    if (!ops_.try_emplace(name, std::move(op)).second)
        return Error{ErrorCode::Conflict, name, "duplicate operator"};
    return {};
}

Status Product::publish(std::string key, Output& output) const {
    if (auto image = std::get_if<ImageAsset>(value.get())) return output.image(std::move(key), *image);
    return output.model(std::move(key), std::get<ModelAsset>(*value));
}

namespace {
std::size_t bytesUsed(const ImageAsset& image) { return image.texture.bytes(); }
std::size_t bytesUsed(const ModelAsset& model) {
    std::size_t size = model.nodes.size() * sizeof(NodeAsset) + model.materials.size() * sizeof(MaterialAsset);
    for (const auto& image : model.images) size += bytesUsed(image);
    for (const auto& mesh : model.meshes) size += render::bytes(mesh.data);
    return size;
}
base::AssetId identity(std::string_view scope, std::string_view key) {
    const auto hi = base::Hasher{}.text("generator").text(scope).text(key).value();
    const auto lo = base::Hasher{}.text("member").text(scope).text(key).value();
    return *base::AssetId::decode(base::hex(hi) + base::hex(lo | 1));
}
}

Status Graph::update(const Registry& registry, std::span<const Node> nodes, std::uint64_t sessionSeed, base::Tick tick) {
    if (scope_.empty() || nodes.size() > 4096)
        return Error{ErrorCode::InvalidValue, scope_, "expected scope and at most 4096 nodes"};
    std::map<std::string, const Node*> declarations;
    for (const auto& n : nodes) {
        if (n.key.empty() || n.key.size() > 256 || n.key.find('\0') != std::string::npos)
            return Error{ErrorCode::InvalidValue, n.location, "invalid member key"};
        if (!declarations.emplace(n.key, &n).second)
            return Error{ErrorCode::Conflict, n.location, "duplicate member " + n.key};
    }
    std::map<std::string, Product> next;
    std::size_t cost = 0, evaluated = 0;
    std::vector<std::string> stack;
    auto visit = [&](auto& self, const Node& node) -> Status {
        if (next.contains(node.key)) return {};
        const auto where = node.location.empty() ? scope_ + "/" + node.key : node.location + " " + node.key;
        if (std::find(stack.begin(), stack.end(), node.key) != stack.end()) {
            std::string cycle;
            for (const auto& name : stack) cycle += name + " -> ";
            return Error{ErrorCode::Cycle, where, cycle + node.key};
        }
        if (stack.size() >= 128) return Error{ErrorCode::OutOfRange, where, "content graph depth exceeds 128"};
        stack.push_back(node.key);
        const auto found = registry.operators().find(node.op);
        if (found == registry.operators().end())
            return Error{ErrorCode::InvalidValue, where, "unknown operator " + node.op};
        const auto& op = found->second;
        if (op.contours != !node.rings.empty())
            return Error{ErrorCode::InvalidValue, where, op.contours ? "expected rings" : "unexpected rings"};
        if (node.inputs.size() != op.inputs)
            return Error{ErrorCode::InvalidValue, where, node.op + " needs " + std::to_string(op.inputs) + " inputs"};
        auto params = op.defaults;
        for (const auto& [name, value] : node.params) {
            if (!params.contains(name) || !std::isfinite(value))
                return Error{ErrorCode::InvalidValue, where, "unknown or non-finite parameter " + name};
            params[name] = value;
        }
        const bool dynamic = node.lifetime == Lifetime::Dynamic;
        const auto seed = node.lifetime == Lifetime::Static ? node.seed :
            base::Hasher{}.u64(node.seed).u64(sessionSeed).value();
        base::Hasher hash;
        hash.text(node.op).u64(op.version).u64(unsigned(node.lifetime)).u64(seed);
        if (dynamic) hash.u64(tick.value);
        for (const auto& [name, value] : params) hash.text(name).f64(value);
        for (const auto& ring : node.rings) {
            hash.u64(ring.size());
            for (auto point : ring) hash.f32(point.x).f32(point.y);
        }
        std::vector<const Value*> inputs;
        for (const auto& key : node.inputs) {
            auto input = declarations.find(key);
            if (input == declarations.end()) return Error{ErrorCode::Undeclared, where, "missing input " + key};
            if (input->second->lifetime > node.lifetime)
                return Error{ErrorCode::Undeclared, where, "input " + key + " requires a later lifetime"};
            if (auto error = self(self, *input->second)) return error;
            const auto& product = next.at(key);
            hash.text(key).u64(product.fingerprint);
            inputs.push_back(product.value.get());
        }
        const auto recipe = hash.value();
        const auto old = products_.find(node.key);
        std::shared_ptr<const Value> value;
        std::uint64_t fingerprint;
        if (old != products_.end() && old->second.recipe == recipe) {
            value = old->second.value;
            fingerprint = old->second.fingerprint;
        } else {
            auto result = op.evaluate({params, inputs, seed, dynamic ? std::optional{tick} : std::nullopt, node.rings});
            if (auto* error = std::get_if<Error>(&result))
                return Error{error->code, where + "/" + error->path, error->message};
            auto& asset = std::get<Value>(result);
            if (auto error = std::visit([](const auto& a) { return validate(a); }, asset))
                return Error{error->code, where + "/" + error->path, error->message};
            fingerprint = std::visit([](const auto& a) { return digest(a); }, asset);
            value = std::make_shared<const Value>(std::move(asset));
            ++evaluated;
        }
        const auto bytes = std::visit([](const auto& a) { return bytesUsed(a); }, *value);
        if (bytes > limit_ - cost) return Error{ErrorCode::OutOfRange, where, "content byte limit exceeded"};
        cost += bytes;
        next.emplace(node.key, Product{identity(scope_, node.key), recipe, fingerprint, node.lifetime, node.location, std::move(value)});
        stack.pop_back();
        return {};
    };
    for (const auto& [key, node] : declarations)
        if (auto error = visit(visit, *node)) return error;
    products_.swap(next);
    evaluated_ = evaluated;
    return {};
}
}
