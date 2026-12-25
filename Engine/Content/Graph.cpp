#include <haniya/content/Evaluate.hpp>
#include <haniya/content/Levels.hpp>
#include <haniya/content/Parallel.hpp>
#include <haniya/base/Digest.hpp>
#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>
#include <utility>

namespace haniya::content {
std::string whereIs(const std::string& scope, const Node&);
std::string_view valueKind(const Value& value) noexcept {
    if (std::holds_alternative<ImageAsset>(value)) return "image";
    if (std::holds_alternative<ModelAsset>(value)) return "model";
    if (std::holds_alternative<ContourSet>(value)) return "profile";
    if (std::holds_alternative<SoundAsset>(value)) return "sound";
    if (std::holds_alternative<FontAsset>(value)) return "font";
    if (std::holds_alternative<SurfaceAsset>(value)) return "material";
    if (std::holds_alternative<SceneAsset>(value) || std::holds_alternative<SceneFile>(value)) return "scene";
    if (std::holds_alternative<DataAsset>(value)) return "data";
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

void addLevels(Product& product) {
    if (product.lifetime != Lifetime::Static || product.internal || product.drawn) return;
    const auto* model = std::get_if<ModelAsset>(product.value.get());
    if (!model || std::none_of(model->meshes.begin(), model->meshes.end(), [](const auto& m) { return wantsLevels(m.data); })) return;
    if (auto made = withLevels(*model)) product.drawn = std::make_shared<const Value>(std::move(*made));
}

void Graph::addLevels() {
    std::vector<Product*> all;
    for (auto& [key, product] : products_) all.push_back(&product);
    inParallel(all.size(), [&](std::size_t i) { content::addLevels(*all[i]); });
}

Status Graph::add(std::vector<Product> products, std::vector<std::string> keys) {
    std::set<const Value*> accounted;
    std::size_t cost = 0;
    const auto count = [&](const Product& product) {
        if (accounted.insert(product.value.get()).second) cost += bytesUsed(*product.value);
    };
    for (const auto& [key, product] : products_) count(product);
    for (std::size_t i = 0; i < products.size(); ++i) {
        count(products[i]);
        if (auto error = limit_.check(keys[i], double(cost))) return error;
    }
    for (std::size_t i = 0; i < products.size(); ++i) products_.insert_or_assign(std::move(keys[i]), std::move(products[i]));
    return {};
}

Status Graph::update(const Registry& registry, std::span<const Node> nodes, std::uint64_t sessionSeed,
                     base::Tick tick, FileReader reader, const std::function<bool(const Node&)>& wanted, const std::function<Status()>& each) {
    if (scope_.empty()) return Error{ErrorCode::InvalidValue, scope_, "expected scope"};
    std::map<std::string, const Node*> declarations;
    for (const auto& n : nodes) {
        if (n.key.empty() || n.key.size() > 256 || n.key.find('\0') != std::string::npos)
            return Error{ErrorCode::InvalidValue, n.location, "invalid member key"};
        if (!declarations.emplace(n.key, &n).second)
            return Error{ErrorCode::Conflict, n.location, "duplicate member " + n.key};
    }

    // Index previous products by recipe so renamed/reordered/duplicated nodes reuse immutable values.
    std::unordered_map<std::uint64_t, const Product*> byRecipe;
    for (const auto& [k, product] : products_) byRecipe.try_emplace(product.recipe, &product);
    Files files;  // Read once per update.
    const Making making{registry, scope_, sessionSeed, tick, std::move(reader)};

    std::map<std::string, Product> next;
    std::set<const Value*> accounted;
    std::size_t cost = 0, evaluated = 0, cached = 0, used = 0;
    std::array<std::size_t, 3> byLifetime{};
    const auto evaluate = [&](const Node& node) -> Status {
        std::optional<Product> made;
        if (const auto ready = provided_.find(node.key); ready != provided_.end()) {
            made = ready->second;
            ++used;
        } else {
            std::vector<const Product*> inputs;
            inputs.reserve(node.inputs.size());
            for (const auto& input : node.inputs) inputs.push_back(&next.at(input));
            const auto known = [&](std::uint64_t recipe) -> const Product* {
                const auto old = products_.find(node.key);
                if (old != products_.end() && old->second.recipe == recipe) return &old->second;
                const auto hit = byRecipe.find(recipe);
                return hit == byRecipe.end() ? nullptr : hit->second;
            };
            auto result = makeProduct(making, node, inputs, known, files, {limit_.bytes - cost, limit_.setting});
            if (auto* error = std::get_if<Error>(&result)) return *error;
            made = std::get<Product>(std::move(result));
            if (std::exchange(made->fresh, false)) ++evaluated, ++byLifetime[std::size_t(node.lifetime)];
            else ++cached;
            if (each)
                if (auto error = each()) return error;
        }
        if (accounted.insert(made->value.get()).second) {
            const auto bytes = bytesUsed(*made->value);
            if (auto error = limit_.check(whereIs(scope_, node), double(cost) + double(bytes))) return error;
            cost += bytes;
        }
        const auto recipe = made->recipe;
        byRecipe.try_emplace(recipe, &next.emplace(node.key, std::move(*made)).first->second);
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
        if (next.contains(key) || (wanted && !wanted(*root))) continue;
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
                return Error{ErrorCode::Undeclared, whereIs(scope_, node), "missing input " + name};
            if (input->second->lifetime > node.lifetime)
                return Error{ErrorCode::Undeclared, whereIs(scope_, node), "input " + name + " requires a later lifetime"};
            if (next.contains(name)) continue;
            if (!open.insert(input->second->key).second) {
                std::string cycle;
                auto from = std::find_if(stack.begin(), stack.end(), [&](const Visit& v) { return v.node->key == name; });
                for (; from != stack.end(); ++from) cycle += from->node->key + " -> ";
                return Error{ErrorCode::Cycle, whereIs(scope_, node), cycle + name};
            }
            stack.push_back({input->second});
        }
    }
    products_.swap(next);
    provided_.clear();
    used_ = used;
    evaluated_ = evaluated;
    cached_ = cached;
    evaluatedByLifetime_ = byLifetime;
    return {};
}
}
