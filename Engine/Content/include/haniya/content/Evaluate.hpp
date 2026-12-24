#pragma once
// One content node on its own: what Graph does for each node, for hosts that schedule nodes
// themselves, such as the build graph.
#include <haniya/content/Graph.hpp>

namespace haniya::content {
using Files = std::map<std::string, Result<std::vector<std::uint8_t>>, std::less<>>;  // Contents or why not, by path.

// A node checked against its operator, with every default filled in.
struct Prepared {
    const Node* node{};
    const Operator* op{};
    std::string where;  // Names the node in errors.
    Params params;
    Options options;
    Arrays arrays;
    std::uint64_t seed{};
    std::map<std::string, const Result<std::vector<std::uint8_t>>*, std::less<>> files;  // Set by readFiles.
};
struct Evaluated {
    Value value;
    std::vector<Loss> losses;
};

[[nodiscard]] Result<Prepared> prepare(const Registry&, const Node&, std::string where, std::uint64_t sessionSeed = 0);
// Reads the declared files, those the operator names and those they name in turn. `files` keeps each
// one, so that nodes read it once.
[[nodiscard]] Status readFiles(Prepared&, const FileReader&, Files& files);
// `inputs` are the values of Node::inputs, in order. Only dynamic nodes are given a tick.
[[nodiscard]] Result<Evaluated> evaluate(const Prepared&, std::span<const Value* const> inputs, std::optional<base::Tick> tick, ByteLimit);

// All of it together.
struct Making {
    const Registry& registry;
    std::string scope;
    std::uint64_t sessionSeed = 0;
    base::Tick tick{};
    FileReader reader{};
};
// Finds what was made before from the same recipe, or nothing.
using Known = std::function<const Product*(std::uint64_t recipe)>;
// `inputs` in the order of the node; `files` are those read before. Any thread can do this if the operator allows it.
Result<Product> makeProduct(const Making&, const Node&, std::span<const Product* const> inputs, const Known&, Files& files, ByteLimit limit);
Product packedProduct(const std::string& scope, const Node&, std::uint64_t fingerprint, std::shared_ptr<const Value> value);
}
