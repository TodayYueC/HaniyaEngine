// Checks and evaluates one content node; Graph and the build graph share it.
#include <haniya/content/Evaluate.hpp>
#include <haniya/base/Digest.hpp>
#include <algorithm>
#include <cmath>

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

std::string_view textOf(const std::vector<std::uint8_t>& bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
}  // namespace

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

namespace {
// Why an operator does not take a parameter: it has another name, or its value another kind.
Error unfit(const std::string& called, const Operator& op, const std::string& name, const std::string& where) {
    const auto list = [](const std::vector<std::string>& of) {
        std::string out;
        for (const auto& each : of) out += (out.empty() ? "" : ", ") + each;
        return out;
    };
    const auto wanted = [&]() -> std::string {
        if (op.defaults.contains(name)) return "a number";
        if (op.arrayDefaults.contains(name)) return "a list of numbers";
        if (const auto it = op.paramMeta.find(name); op.stringDefaults.contains(name)) return it != op.paramMeta.end() && !it->second.choices.empty() ? "one of " + list(it->second.choices) : "a text";
        return op.blobs.contains(name) ? "a TypedArray" : "";
    }();
    if (!wanted.empty()) return {ErrorCode::InvalidValue, where, "parameter " + name + " of " + called + " expects " + wanted};
    std::vector<std::string> known;
    const auto add = [&](const auto& of) { for (const auto& each : of) known.push_back(each.first); };
    add(op.defaults), add(op.stringDefaults), add(op.arrayDefaults), add(op.blobs);
    std::sort(known.begin(), known.end());
    known.erase(std::unique(known.begin(), known.end()), known.end());
    return {ErrorCode::InvalidValue, where, name + " is not a parameter of " + called + (known.empty() ? ", which takes none" : ", which takes " + list(known))};
}
}  // namespace

Result<Prepared> prepare(const Registry& registry, const Node& node, std::string where, std::uint64_t sessionSeed) {
    const auto found = registry.operators().find(node.op);
    if (found == registry.operators().end()) return Error{ErrorCode::InvalidValue, where, "unknown operator " + node.op};
    const auto& op = found->second;
    if (!op.optionalContours && op.contours != !node.rings.empty())
        return Error{ErrorCode::InvalidValue, where, op.contours ? "expected rings" : "unexpected rings"};
    const auto maxIn = op.more ? SIZE_MAX : op.maxInputs.value_or(op.inputs);
    if (node.inputs.size() < op.inputs || node.inputs.size() > maxIn)
        return Error{ErrorCode::InvalidValue, where,
                     node.op + " needs " + (op.inputs == maxIn ? std::to_string(op.inputs) : op.more ? std::to_string(op.inputs) + " or more"
                         : std::to_string(op.inputs) + ".." + std::to_string(maxIn)) + " inputs"};
    Prepared out{&node, &op, {}, op.defaults, op.stringDefaults, op.arrayDefaults};
    for (const auto& [name, value] : node.params) {
        if (!out.params.contains(name)) return unfit(node.op, op, name, where);
        if (!std::isfinite(value)) return Error{ErrorCode::InvalidValue, where, "parameter " + name + " is not a finite number"};
        if (auto it = op.paramMeta.find(name); it != op.paramMeta.end()) {
            if (it->second.integer && value != std::floor(value))
                return Error{ErrorCode::InvalidValue, where, "parameter " + name + " must be an integer"};
            if (it->second.min && value < *it->second.min)
                return Error{ErrorCode::OutOfRange, where, "parameter " + name + " is below minimum"};
            if (it->second.max && value > *it->second.max)
                return Error{ErrorCode::OutOfRange, where, "parameter " + name + " is above maximum"};
        }
        out.params[name] = value;
    }
    for (const auto& [name, value] : node.options) {
        if (!out.options.contains(name)) return unfit(node.op, op, name, where);
        if (auto it = op.paramMeta.find(name); it != op.paramMeta.end() && !it->second.choices.empty()) {
            if (std::find(it->second.choices.begin(), it->second.choices.end(), value) == it->second.choices.end())
                return Error{ErrorCode::InvalidValue, where, "invalid value '" + value + "' for option " + name};
        }
        out.options[name] = value;
    }
    for (const auto& [name, values] : node.arrays) {
        if (!out.arrays.contains(name)) return unfit(node.op, op, name, where);
        if (!std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v); }))
            return Error{ErrorCode::InvalidValue, where, "non-finite value in array " + name};
        out.arrays[name] = values;
    }
    for (const auto& [name, data] : node.blobs)
        if (!op.blobs.contains(name)) return unfit(node.op, op, name, where);
    out.seed = node.lifetime == Lifetime::Static ? node.seed : base::Hasher{}.u64(node.seed).u64(sessionSeed).value();
    out.where = std::move(where);
    return out;
}

Status readFiles(Prepared& prepared, const FileReader& reader, Files& files) {
    const auto& op = *prepared.op;
    auto wanted = prepared.node->declaredFiles;
    if (!op.file.empty()) wanted.push_back(prepared.options.at(op.file));
    for (const auto& path : wanted) {
        const auto where = prepared.where + "/" + path;
        if (!validRelativePath(path)) return Error{ErrorCode::OutsideRoot, where, "declared file must be a clean root-relative path"};
        if (prepared.files.contains(path)) continue;
        if (!reader) return Error{ErrorCode::MissingInput, where, "no file reader configured for declared file " + path};
        std::vector<std::string> todo{path};
        while (!todo.empty()) {
            const auto next = std::move(todo.back());
            todo.pop_back();
            auto it = files.find(next);
            if (it == files.end()) it = files.emplace(next, reader(next)).first;
            prepared.files.emplace(next, &it->second);
            if (auto* error = std::get_if<Error>(&it->second)) {
                if (next == path) return Error{error->code, where, error->message};
                continue;
            }
            if (!op.references) continue;
            for (auto& other : op.references(next, textOf(std::get<0>(it->second))))
                if (validRelativePath(other) && !prepared.files.contains(other)) todo.push_back(std::move(other));
        }
    }
    return {};
}

Result<Evaluated> evaluate(const Prepared& prepared, std::span<const Value* const> inputs, std::optional<base::Tick> tick, ByteLimit limit) {
    const auto& op = *prepared.op;
    const auto& node = *prepared.node;
    const auto& where = prepared.where;
    for (std::size_t i = 0; i < inputs.size() && !op.inputKinds.empty() && (op.more || i < op.inputKinds.size()); ++i)
        if (const auto& kind = op.inputKinds[std::min(i, op.inputKinds.size() - 1)]; !kind.empty() && kind != "any" && valueKind(*inputs[i]) != kind)
            return Error{ErrorCode::InvalidValue, where, "input " + std::to_string(i + 1) + " (" + node.inputs[i] + ") expected " + kind +
                                                             ", got " + std::string(valueKind(*inputs[i]))};
    const std::function<Result<std::string_view>(std::string_view)> view = [&](std::string_view path) -> Result<std::string_view> {
        if (!validRelativePath(path))
            return Error{ErrorCode::OutsideRoot, std::string(path), "file path must be a clean root-relative path"};
        const auto it = prepared.files.find(path);
        if (it == prepared.files.end())
            return Error{ErrorCode::Undeclared, std::string(path),
                         "undeclared file access '" + std::string(path) + "'; add it to generator files"};
        if (auto* error = std::get_if<Error>(it->second)) return *error;
        return textOf(std::get<0>(*it->second));
    };
    const std::function<Result<std::vector<std::uint8_t>>(std::string_view)> read = [&](std::string_view path) -> Result<std::vector<std::uint8_t>> {
        auto seen = view(path);
        if (auto* error = std::get_if<Error>(&seen)) return *error;
        return std::get<0>(*prepared.files.find(path)->second);
    };
    std::vector<Loss> losses;
    const Request request{prepared.params, inputs, prepared.seed, tick, node.rings, node.key, node.lifetime, &prepared.options,
                          &prepared.arrays, &read, &node.blobs, limit, &view, &losses};
    auto result = op.evaluate(request);
    if (auto* error = std::get_if<Error>(&result))
        return Error{error->code, error->path.empty() ? where : where + "/" + error->path, error->message};
    auto& value = std::get<Value>(result);
    if (!op.outputKind.empty() && op.outputKind != "any" && valueKind(value) != op.outputKind)
        return Error{ErrorCode::InvalidValue, where,
                     "operator output kind mismatch: expected " + op.outputKind + ", got " + std::string(valueKind(value))};
    if (auto error = std::visit([](const auto& a) { return validate(a); }, value))
        return Error{error->code, where + "/" + error->path, error->message};
    return Evaluated{std::move(value), std::move(losses)};
}
}
