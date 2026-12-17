#pragma once
#include <haniya/content/Geometry.hpp>
#include <haniya/base/Id.hpp>
#include <functional>
#include <memory>
#include <span>
#include <variant>

namespace haniya::content {
enum class Lifetime { Static, Load, Dynamic };
using Value = std::variant<ImageAsset, ModelAsset>;
using Params = std::map<std::string, double>;
struct Node {
    std::string key, op;
    Params params;
    std::vector<std::string> inputs;
    Lifetime lifetime = Lifetime::Static;
    std::uint64_t seed{};
    std::string location;
    std::vector<Contour> rings;
};

struct Request {
    const Params& params;
    std::span<const Value* const> inputs;
    std::uint64_t seed;
    std::optional<base::Tick> tick; // Only dynamic nodes receive a clock.
    std::span<const Contour> rings;
};

struct Operator {
    std::uint32_t version{};
    Params defaults;
    std::size_t inputs{};
    std::function<Result<Value>(const Request&)> evaluate;
    bool contours = false;
};

class Registry {
public:
    [[nodiscard]] Status add(std::string name, Operator op);
    const auto& operators() const { return ops_; }
    static Registry standard();
private:
    std::map<std::string, Operator> ops_;
};

struct Product {
    base::AssetId id;
    std::uint64_t recipe, fingerprint;
    Lifetime lifetime;
    std::string location;
    std::shared_ptr<const Value> value;
    [[nodiscard]] Status publish(std::string key, Output& output) const;
};

// One namespace per module or author object. Failed updates retain the last
// complete set. Shared results are immutable and can outlive the graph.
class Graph {
public:
    explicit Graph(std::string scope, std::size_t byteLimit = 64u << 20)
        : scope_(std::move(scope)), limit_(byteLimit) {}
    [[nodiscard]] Status update(const Registry&, std::span<const Node>, std::uint64_t sessionSeed = 0,
                                base::Tick tick = {});
    const auto& products() const { return products_; }
    std::size_t evaluated() const { return evaluated_; }
private:
    std::string scope_;
    std::size_t limit_;
    std::map<std::string, Product> products_;
    std::size_t evaluated_{};
};
}
