#pragma once
#include <haniya/content/Geometry.hpp>
#include <haniya/base/Id.hpp>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace haniya::content {
enum class Lifetime { Static, Load, Dynamic };
using Value = std::variant<ImageAsset, ModelAsset, ContourSet>;
using Params = std::map<std::string, double>;
using Options = std::map<std::string, std::string>;
using Arrays = std::map<std::string, std::vector<double>>;
using FileReader = std::function<Result<std::vector<std::uint8_t>>(std::string_view)>;

std::string_view valueKind(const Value&) noexcept;
std::string_view lifetimeName(Lifetime) noexcept;
base::AssetId deriveAssetId(base::ObjectId owner, std::span<const std::string_view> memberKey);

struct ParamMeta {
    std::string description;
    std::optional<double> min, max;
    bool integer = false;
    std::vector<std::string> choices;
};

struct Node {
    std::string key, op;
    Params params;
    std::vector<std::string> inputs;
    Lifetime lifetime = Lifetime::Static;
    std::uint64_t seed{};
    std::string location;
    std::vector<Contour> rings;
    Options options;
    Arrays arrays;
    std::vector<std::string> declaredFiles;
    std::vector<std::string> memberPath;
    bool internal = false;
};

struct Request {
    const Params& params;
    std::span<const Value* const> inputs;
    std::uint64_t seed;
    std::optional<base::Tick> tick; // Only dynamic nodes receive a clock.
    std::span<const Contour> rings;
    std::string_view key{};
    Lifetime lifetime = Lifetime::Static;
    const Options* options{};
    const Arrays* arrays{};
    const std::function<Result<std::vector<std::uint8_t>>(std::string_view)>* readFileFn{};

    std::string_view option(std::string_view name, std::string_view fallback = {}) const;
    std::span<const double> array(std::string_view name) const;
    Result<std::vector<std::uint8_t>> readFile(std::string_view path) const;
    Error readClock(std::string_view what = "wall clock") const;
    Error readRuntimeState(std::string_view what = "runtime state") const;
    Result<base::Tick> readTick() const;
};

struct Operator {
    std::uint32_t version{};
    Params defaults;
    std::size_t inputs{};
    std::function<Result<Value>(const Request&)> evaluate;
    bool contours = false;
    std::optional<std::size_t> maxInputs;
    std::vector<std::string> inputKinds;
    std::string outputKind;
    Options stringDefaults;
    Arrays arrayDefaults;
    std::map<std::string, ParamMeta> paramMeta;
    std::string category, summary, example, owner;
    bool optionalContours = false;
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
    std::vector<std::string> memberPath;
    bool internal = false;
    [[nodiscard]] Status publish(std::string key, Output& output) const;
    std::string_view kind() const noexcept { return value ? valueKind(*value) : "unknown"; }
};

// One namespace per module or author object. Failed updates retain the last
// complete set. Shared results are immutable and can outlive the graph.
class Graph {
public:
    explicit Graph(std::string scope, std::size_t byteLimit = 64u << 20)
        : scope_(std::move(scope)), limit_(byteLimit) {}
    [[nodiscard]] Status update(const Registry&, std::span<const Node>, std::uint64_t sessionSeed = 0,
                                base::Tick tick = {}, FileReader reader = {});
    const auto& products() const { return products_; }
    std::size_t evaluated() const noexcept { return evaluated_; }
    std::size_t cached() const noexcept { return cached_; }
    std::size_t evaluatedByLifetime(Lifetime l) const noexcept { return evaluatedByLifetime_[std::size_t(l)]; }
private:
    std::string scope_;
    std::size_t limit_;
    std::map<std::string, Product> products_;
    std::size_t evaluated_{};
    std::size_t cached_{};
    std::array<std::size_t, 3> evaluatedByLifetime_{};
};
}
