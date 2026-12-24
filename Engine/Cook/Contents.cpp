// Static content as build nodes. Each does what the content graph does for one of its nodes.
#include "Internal.hpp"
#include <haniya/base/Sha256.hpp>
#include <haniya/content/Codec.hpp>
#include <haniya/content/Evaluate.hpp>
#include <haniya/content/Levels.hpp>
#include <algorithm>
#include <charconv>

namespace haniya::cook {
namespace {
std::string text(double value) {
    char buffer[32];
    return {buffer, std::to_chars(buffer, buffer + sizeof buffer, value).ptr};
}
template<class T> std::string digest(std::span<const T> values) {
    return base::sha256(std::span(reinterpret_cast<const std::uint8_t*>(values.data()), values.size_bytes())) + " (" + std::to_string(values.size()) + ")";
}
std::string idOf(const content::Node& node) { return (node.op.starts_with("asset.") ? "import:" : "content:") + node.key; }

// Two nodes that differ in their names only.
bool twins(const content::Node& a, const content::Node& b) {
    return a.op == b.op && a.lifetime == b.lifetime && a.seed == b.seed && a.params == b.params && a.inputs == b.inputs && a.options == b.options &&
           a.arrays == b.arrays && a.blobs == b.blobs && a.declaredFiles == b.declaredFiles && a.rings.size() == b.rings.size() &&
           std::equal(a.rings.begin(), a.rings.end(), b.rings.begin(), [](const content::Contour& x, const content::Contour& y) {
               return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin(), [](auto p, auto q) { return p.x == q.x && p.y == q.y; });
           });
}

Result<Node> nodeOf(const Opened& project, const content::Node& node, std::vector<std::string> inputs) {
    const auto where = (node.location.empty() ? "" : node.location + " ") + node.key;
    auto prepared = content::prepare(project.registry, node, where);
    if (auto* error = std::get_if<Error>(&prepared)) return *error;
    const auto& p = std::get<content::Prepared>(prepared);
    Node out{idOf(node), node.op.starts_with("asset.") ? "import" : "content", node.op, std::to_string(p.op->version) + ", " + engineVersion()};
    out.place = node.location;
    out.seed = p.seed;
    out.inputs = std::move(inputs);
    for (const auto& [name, value] : p.params) out.params.emplace_back(name, text(value));
    for (const auto& [name, value] : p.options) out.params.emplace_back("option " + name, value);
    for (const auto& [name, values] : p.arrays) out.params.emplace_back("list " + name, digest(std::span<const double>(values)));
    for (const auto& [name, bytes] : node.blobs) out.params.emplace_back("data " + name, digest(std::span<const std::uint8_t>(bytes)));
    for (std::size_t i = 0; i < node.rings.size(); ++i)
        out.params.emplace_back("ring " + std::to_string(i + 1), digest(std::span<const render::Vec2>(node.rings[i])));
    for (std::size_t i = 0; i < node.declaredFiles.size(); ++i) out.params.emplace_back("reads " + std::to_string(i + 1), node.declaredFiles[i]);
    // What an extension does may change with its library, and so may any file it could decode.
    if (!p.op->owner.empty() || out.kind == "import") out.params.insert(out.params.end(), project.libraries.begin(), project.libraries.end());
    out.alone = !project.libraries.empty() && (!p.op->owner.empty() || out.kind == "import");
    out.run = [&project, kept = std::make_shared<const content::Node>(node), where](Context& context) -> Result<Made> {
        auto again = content::prepare(project.registry, *kept, where);
        if (auto* error = std::get_if<Error>(&again)) return *error;
        auto& ready = std::get<content::Prepared>(again);
        content::Files files;
        if (auto error = content::readFiles(ready, readerOf(project, context), files)) return *error;
        std::vector<content::Value> values;
        for (std::size_t i = 0; i < context.inputs.size(); ++i) {
            auto value = content::decodeValue(*context.inputs[i], kept->inputs[i]);
            if (auto* error = std::get_if<Error>(&value)) return *error;
            values.push_back(std::get<content::Value>(std::move(value)));
        }
        std::vector<const content::Value*> pointers;
        for (const auto& value : values) pointers.push_back(&value);
        auto made = content::evaluate(ready, pointers, std::nullopt, project.limit);
        if (auto* error = std::get_if<Error>(&made)) return *error;
        const auto& [value, losses] = std::get<content::Evaluated>(made);
        Made result{content::encode(value)};
        for (const auto& loss : losses) result.note += (result.note.empty() ? "" : "\n") + loss.where + ": " + loss.what;
        return result;
    };
    return out;
}
// The model with levels of detail as the game draws it, or nothing where it needs none.
Node levelsOf(const content::Node& node) {
    Node out{"levels:" + node.key, "content", "levels", engineVersion()};
    out.place = node.location;
    out.inputs = {idOf(node)};
    out.run = [key = node.key](Context& context) -> Result<Made> {
        auto value = content::decodeValue(*context.inputs[0], key);
        if (auto* error = std::get_if<Error>(&value)) return *error;
        const auto* model = std::get_if<content::ModelAsset>(&std::get<content::Value>(value));
        auto made = model ? content::withLevels(*model) : std::nullopt;
        return Made{made ? content::encode(content::Value(std::move(*made))) : Bytes{}};
    };
    return out;
}
}  // namespace

bool drawsLevels(const Opened& project, const content::Node& node) {
    const auto& kind = project.registry.operators().at(node.op).outputKind;
    return project.manifest.optimize.levels && !node.internal && node.lifetime == content::Lifetime::Static && (kind.empty() || kind == "any" || kind == "model");
}

Status contentNodes(const Opened& project, const script::Program& program, std::vector<Node>& out) {
    std::map<std::string, const content::Node*> all;
    std::set<std::string> used;
    std::multimap<std::string, const content::Node*> named;  // By operator.
    for (const auto& node : program.nodes) {
        all.emplace(node.key, &node);
        used.insert(node.inputs.begin(), node.inputs.end());
        if (!node.internal) named.emplace(node.op, &node);
    }
    // A load asset made from a static node repeats it when the game loads.
    for (std::size_t i = 0; i < program.nodes.size() && i < program.declared.size(); ++i)
        if (program.declared[i].kind == script::Declared::Kind::Node && program.nodes[i].lifetime != content::Lifetime::Static) used.insert(program.declared[i].from);
    for (const auto& node : program.nodes) {
        if (node.lifetime != content::Lifetime::Static) continue;
        if (node.internal && !used.contains(node.key)) {
            // defineAsset copied it under its name, so it is there already.
            const auto [from, to] = named.equal_range(node.op);
            if (std::any_of(from, to, [&](const auto& other) { return twins(node, *other.second); })) continue;
        }
        std::vector<std::string> inputs;
        for (const auto& input : node.inputs) {
            const auto it = all.find(input);
            if (it == all.end()) return Error{ErrorCode::Undeclared, node.location + " " + node.key, "missing input " + input};
            if (it->second->lifetime != content::Lifetime::Static)
                return Error{ErrorCode::Undeclared, node.location + " " + node.key, "input " + input + " requires a later lifetime"};
            inputs.push_back(idOf(*it->second));
        }
        auto made = nodeOf(project, node, std::move(inputs));
        if (auto* error = std::get_if<Error>(&made)) return *error;
        out.push_back(std::get<Node>(std::move(made)));
        if (drawsLevels(project, node)) out.push_back(levelsOf(node));
    }
    return {};
}

Status soundNodes(Opened& project, std::vector<Node>& out) {
    for (const auto& [name, path] : project.manifest.sounds) {
        content::Node node;
        node.key = "sounds." + name;
        node.op = "asset.sound";
        node.options["path"] = path;
        auto made = nodeOf(project, node, {});
        if (auto* error = std::get_if<Error>(&made)) return *error;
        std::get<Node>(made).place = "project.haniya";
        out.push_back(std::get<Node>(std::move(made)));
    }
    return {};
}
}
