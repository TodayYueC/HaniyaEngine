#include <haniya/content/Graph.hpp>
#include <haniya/base/Digest.hpp>
#include <algorithm>
#include <cmath>
#include <set>

namespace haniya::content {
namespace {
bool validRelativePath(std::string_view path) {
    if (path.empty() || path.size() > 512 || path.front() == '/' || path.back() == '/') return false;
    if (path.find('\0') != std::string_view::npos || path.find('\\') != std::string_view::npos) return false;
    std::size_t start = 0;
    while (start <= path.size()) {
        const auto slash = path.find('/', start);
        const auto part = path.substr(start, slash == std::string_view::npos ? path.size() - start : slash - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return true;
}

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

std::string_view Request::option(std::string_view name, std::string_view fallback) const {
    if (!options) return fallback;
    const auto it = options->find(std::string(name));
    return it == options->end() ? fallback : std::string_view(it->second);
}

std::span<const double> Request::array(std::string_view name) const {
    if (!arrays) return {};
    const auto it = arrays->find(std::string(name));
    return it == arrays->end() ? std::span<const double>{} : std::span<const double>(it->second);
}

const std::vector<std::uint8_t>* Request::blob(std::string_view name) const {
    if (!blobs) return nullptr;
    const auto it = blobs->find(std::string(name));
    return it == blobs->end() ? nullptr : &it->second;
}

Result<std::vector<std::uint8_t>> Request::readFile(std::string_view path) const {
    if (!validRelativePath(path))
        return Error{ErrorCode::OutsideRoot, std::string(path), "file path must be a clean root-relative path"};
    if (!readFileFn || !*readFileFn)
        return Error{ErrorCode::Undeclared, std::string(path), "undeclared file access: " + std::string(path)};
    return (*readFileFn)(path);
}

Error Request::readClock(std::string_view what) const {
    return Error{ErrorCode::Undeclared, std::string(what),
                 std::string(lifetimeName(lifetime)) + " generator cannot read " + std::string(what) + "; use dynamic"};
}

Error Request::readRuntimeState(std::string_view what) const {
    return Error{ErrorCode::Undeclared, std::string(what),
                 std::string(lifetimeName(lifetime)) + " generator cannot read " + std::string(what) + "; use dynamic"};
}

Result<base::Tick> Request::readTick() const {
    if (!tick)
        return Error{ErrorCode::Undeclared, "tick",
                     std::string(lifetimeName(lifetime)) + " generator cannot read simulation tick; use dynamic"};
    return *tick;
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
    };
    std::map<std::uint64_t, Made> byRecipe;
    for (const auto& [k, product] : products_)
        byRecipe.try_emplace(product.recipe, Made{product.value, product.fingerprint, product.losses});
    std::map<std::string, Result<std::vector<std::uint8_t>>, std::less<>> files;  // Read once per update.

    const auto whereIs = [&](const Node& node) {
        return node.location.empty() ? scope_ + "/" + node.key : node.location + " " + node.key;
    };
    std::map<std::string, Product> next;
    std::set<const Value*> accounted;
    std::size_t cost = 0, evaluated = 0, cached = 0;
    std::array<std::size_t, 3> byLifetime{};
    const auto evaluate = [&](const Node& node) -> Status {
        const auto where = whereIs(node);
        const auto found = registry.operators().find(node.op);
        if (found == registry.operators().end())
            return Error{ErrorCode::InvalidValue, where, "unknown operator " + node.op};
        const auto& op = found->second;
        if (!op.optionalContours && op.contours != !node.rings.empty())
            return Error{ErrorCode::InvalidValue, where, op.contours ? "expected rings" : "unexpected rings"};
        const auto maxIn = op.maxInputs.value_or(op.inputs);
        if (node.inputs.size() < op.inputs || node.inputs.size() > maxIn)
            return Error{ErrorCode::InvalidValue, where,
                         node.op + " needs " + (op.inputs == maxIn ? std::to_string(op.inputs)
                             : std::to_string(op.inputs) + ".." + std::to_string(maxIn)) + " inputs"};
        auto params = op.defaults;
        for (const auto& [name, value] : node.params) {
            if (!params.contains(name) || !std::isfinite(value))
                return Error{ErrorCode::InvalidValue, where, "unknown or non-finite parameter " + name};
            if (auto it = op.paramMeta.find(name); it != op.paramMeta.end()) {
                if (it->second.integer && value != std::floor(value))
                    return Error{ErrorCode::InvalidValue, where, "parameter " + name + " must be an integer"};
                if (it->second.min && value < *it->second.min)
                    return Error{ErrorCode::OutOfRange, where, "parameter " + name + " is below minimum"};
                if (it->second.max && value > *it->second.max)
                    return Error{ErrorCode::OutOfRange, where, "parameter " + name + " is above maximum"};
            }
            params[name] = value;
        }
        auto options = op.stringDefaults;
        for (const auto& [name, value] : node.options) {
            if (!options.contains(name))
                return Error{ErrorCode::InvalidValue, where, "unknown option " + name};
            if (auto it = op.paramMeta.find(name); it != op.paramMeta.end() && !it->second.choices.empty()) {
                if (std::find(it->second.choices.begin(), it->second.choices.end(), value) == it->second.choices.end())
                    return Error{ErrorCode::InvalidValue, where, "invalid value '" + value + "' for option " + name};
            }
            options[name] = value;
        }
        auto arrays = op.arrayDefaults;
        for (const auto& [name, values] : node.arrays) {
            if (!arrays.contains(name))
                return Error{ErrorCode::InvalidValue, where, "unknown array " + name};
            for (std::size_t i = 0; i < values.size(); ++i)
                if (!std::isfinite(values[i]))
                    return Error{ErrorCode::InvalidValue, where, "non-finite value in array " + name};
            arrays[name] = values;
        }

        for (const auto& [name, data] : node.blobs) {
            (void)data;
            if (!op.blobs.contains(name))
                return Error{ErrorCode::InvalidValue, where, "parameter " + name + " does not take a TypedArray"};
        }

        // Declared file inputs are validated, read, and hashed into the recipe before evaluation.
        std::map<std::string, const Result<std::vector<std::uint8_t>>*, std::less<>> declared;
        const auto textOf = [](const std::vector<std::uint8_t>& bytes) {
            return std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        };
        const auto declare = [&](const std::string& path) -> const Result<std::vector<std::uint8_t>>& {
            auto it = files.find(path);
            if (it == files.end()) it = files.emplace(path, reader(path)).first;
            declared.emplace(path, &it->second);
            return it->second;
        };
        auto wanted = node.declaredFiles;
        if (!op.file.empty()) wanted.push_back(options.at(op.file));
        for (const auto& path : wanted) {
            if (!validRelativePath(path))
                return Error{ErrorCode::OutsideRoot, where + "/" + path, "declared file must be a clean root-relative path"};
            if (declared.contains(path)) continue;
            if (!reader)
                return Error{ErrorCode::MissingInput, where + "/" + path, "no file reader configured for declared file " + path};
            std::vector<std::string> todo{path};
            while (!todo.empty()) {
                const auto next = std::move(todo.back());
                todo.pop_back();
                const auto& loaded = declare(next);
                if (auto* error = std::get_if<Error>(&loaded)) {
                    if (next == path) return Error{error->code, where + "/" + path, error->message};
                    continue;
                }
                if (!op.references) continue;
                for (auto& other : op.references(next, textOf(std::get<0>(loaded))))
                    if (validRelativePath(other) && !declared.contains(other)) todo.push_back(std::move(other));
            }
        }

        const bool dynamic = node.lifetime == Lifetime::Dynamic;
        const auto seed = node.lifetime == Lifetime::Static ? node.seed :
            base::Hasher{}.u64(node.seed).u64(sessionSeed).value();
        base::Hasher hash;
        hash.text(node.op).u64(op.version).u64(unsigned(node.lifetime)).u64(seed);
        if (dynamic) hash.u64(tick.value);
        for (const auto& [name, value] : params) hash.text(name).f64(value);
        for (const auto& [name, value] : options) hash.text("opt:" + name).text(value);
        for (const auto& [name, values] : arrays) {
            hash.text("arr:" + name).u64(values.size());
            for (double v : values) hash.f64(v);
        }
        for (const auto& [name, bytes] : node.blobs) {
            hash.text("blob:" + name).u64(bytes.size());
            if (!bytes.empty()) hash.text({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
        }
        for (const auto& [path, content] : declared) {
            const auto* bytes = std::get_if<0>(content);
            hash.text("file:" + path).u64(bytes ? bytes->size() : UINT64_MAX);
            if (bytes && !bytes->empty()) hash.text(textOf(*bytes));
        }
        for (const auto& ring : node.rings) {
            hash.u64(ring.size());
            for (auto point : ring) hash.f32(point.x).f32(point.y);
        }
        std::vector<const Value*> inputs;
        inputs.reserve(node.inputs.size());
        for (std::size_t idx = 0; idx < node.inputs.size(); ++idx) {
            const auto& depKey = node.inputs[idx];
            const auto& product = next.at(depKey);
            if (idx < op.inputKinds.size() && !op.inputKinds[idx].empty() && op.inputKinds[idx] != "any" &&
                product.kind() != op.inputKinds[idx])
                return Error{ErrorCode::InvalidValue, where,
                             "input " + std::to_string(idx + 1) + " (" + depKey + ") expected " + op.inputKinds[idx] +
                             ", got " + std::string(product.kind())};
            // Hash slot index + upstream fingerprint (not upstream node's key name) so renaming
            // or rewriting an upstream rule with identical output preserves downstream cache hits.
            hash.u64(idx).u64(product.fingerprint);
            inputs.push_back(product.value.get());
        }
        const auto recipe = hash.value();
        std::shared_ptr<const Value> value;
        std::uint64_t fingerprint = 0;
        std::shared_ptr<const std::vector<Loss>> losses;
        const auto old = products_.find(node.key);
        if (old != products_.end() && old->second.recipe == recipe) {
            value = old->second.value;
            fingerprint = old->second.fingerprint;
            losses = old->second.losses;
            ++cached;
        } else if (auto hit = byRecipe.find(recipe); hit != byRecipe.end()) {
            value = hit->second.value;
            fingerprint = hit->second.fingerprint;
            losses = hit->second.losses;
            ++cached;
        } else {
            const std::function<Result<std::string_view>(std::string_view)> auditedView =
                [&](std::string_view path) -> Result<std::string_view> {
                    if (!validRelativePath(path))
                        return Error{ErrorCode::OutsideRoot, std::string(path), "file path must be a clean root-relative path"};
                    auto it = declared.find(path);
                    if (it == declared.end())
                        return Error{ErrorCode::Undeclared, std::string(path),
                                     "undeclared file access '" + std::string(path) + "'; add it to generator files"};
                    if (auto* error = std::get_if<Error>(it->second)) return *error;
                    return textOf(std::get<0>(*it->second));
                };
            const std::function<Result<std::vector<std::uint8_t>>(std::string_view)> auditedRead =
                [&](std::string_view path) -> Result<std::vector<std::uint8_t>> {
                    auto view = auditedView(path);
                    if (auto* error = std::get_if<Error>(&view)) return *error;
                    return std::get<0>(*declared.find(path)->second);
                };
            std::vector<Loss> reported;
            Request req{params, inputs, seed, dynamic ? std::optional{tick} : std::nullopt, node.rings,
                        node.key, node.lifetime, &options, &arrays, &auditedRead, &node.blobs, {limit_.bytes - cost, limit_.setting}, &auditedView, &reported};
            auto result = op.evaluate(req);
            if (auto* error = std::get_if<Error>(&result))
                return Error{error->code, error->path.empty() ? where : where + "/" + error->path, error->message};
            auto& asset = std::get<Value>(result);
            if (!op.outputKind.empty() && op.outputKind != "any" && valueKind(asset) != op.outputKind)
                return Error{ErrorCode::InvalidValue, where,
                             "operator output kind mismatch: expected " + op.outputKind + ", got " + std::string(valueKind(asset))};
            if (auto error = std::visit([](const auto& a) { return validate(a); }, asset))
                return Error{error->code, where + "/" + error->path, error->message};
            fingerprint = std::visit([](const auto& a) { return digest(a); }, asset);
            value = std::make_shared<const Value>(std::move(asset));
            if (!reported.empty()) losses = std::make_shared<const std::vector<Loss>>(std::move(reported));
            byRecipe.emplace(recipe, Made{value, fingerprint, losses});
            ++evaluated;
            ++byLifetime[std::size_t(node.lifetime)];
        }
        if (accounted.insert(value.get()).second) {
            const auto bytes = std::visit([](const auto& a) { return bytesUsed(a); }, *value);
            if (auto error = limit_.check(where, double(cost) + double(bytes))) return error;
            cost += bytes;
        }
        next.emplace(node.key, Product{identity(scope_, node.key), recipe, fingerprint, node.lifetime,
                                       node.location, std::move(value), node.memberPath, node.internal, std::move(losses)});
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
            if (stack.back().input == node.inputs.size()) {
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
    evaluated_ = evaluated;
    cached_ = cached;
    evaluatedByLifetime_ = byLifetime;
    return {};
}
}
