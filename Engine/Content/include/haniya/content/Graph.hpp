#pragma once
#include <haniya/content/Geometry.hpp>
#include <haniya/content/Scene.hpp>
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
using Value = std::variant<ImageAsset, ModelAsset, ContourSet, SoundAsset, FontAsset, SurfaceAsset, SceneAsset>;
using Params = std::map<std::string, double>;
using Options = std::map<std::string, std::string>;
using Arrays = std::map<std::string, std::vector<double>>;
using Blobs = std::map<std::string, std::vector<std::uint8_t>>;  // Raw little-endian bytes.
using FileReader = std::function<Result<std::vector<std::uint8_t>>(std::string_view)>;

std::string_view valueKind(const Value&) noexcept;
std::string_view lifetimeName(Lifetime) noexcept;
base::AssetId deriveAssetId(base::ObjectId owner, std::span<const std::string_view> memberKey);

struct ParamMeta {
    std::string description;
    std::optional<double> min, max;
    bool integer = false;
    bool boolean = false;  // 0 or 1; TypeScript also accepts true and false.
    std::vector<std::string> choices;
};

// How a TypedArray is stored in Blobs, whatever element type the script used.
enum class Element : std::uint8_t { Float32, Uint32, Bytes };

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
    Blobs blobs;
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
    const Blobs* blobs{};
    ByteLimit limit{};  // For what the operator is about to allocate.
    // Declared files without copies, and where to report what could not be represented.
    const std::function<Result<std::string_view>(std::string_view)>* viewFileFn{};
    std::vector<Loss>* losses{};

    std::string_view option(std::string_view name, std::string_view fallback = {}) const;
    std::span<const double> array(std::string_view name) const;
    const std::vector<std::uint8_t>* blob(std::string_view name) const;  // Null when not given.
    Result<std::vector<std::uint8_t>> readFile(std::string_view path) const;
    Error readClock(std::string_view what = "wall clock") const;
    Error readRuntimeState(std::string_view what = "runtime state") const;
    Result<base::Tick> readTick() const;
};

struct Operator {
    std::uint32_t version{};
    Params defaults{};
    std::size_t inputs{};
    std::function<Result<Value>(const Request&)> evaluate;
    bool contours = false;
    std::optional<std::size_t> maxInputs{};
    std::vector<std::string> inputKinds{};
    std::vector<std::string> inputNames{};  // For the declarations, where they are known.
    bool more = false;                      // Any number of inputs may follow, of the last kind.
    std::string outputKind{};
    Options stringDefaults{};
    Arrays arrayDefaults{};
    std::map<std::string, ParamMeta> paramMeta{};
    std::string category{}, summary{}, example{}, owner{};
    bool optionalContours = false;
    std::map<std::string, Element> blobs{};  // Parameters that also take TypedArrays.
    std::string file{};  // The option that names a file to read, if any. It is declared by itself.
    // Files a declared file names in turn (the buffers of a glTF), relative to the project root. They
    // are read and hashed with it. A file that cannot be read is reported when the operator asks for it.
    std::function<std::vector<std::string>(std::string_view path, std::string_view bytes)> references{};
};

class Registry {
public:
    [[nodiscard]] Status add(std::string name, Operator op);
    const auto& operators() const { return ops_; }
    static Registry standard();
    // True for built-in and extension operators that make one mesh from parameters alone; those
    // are also available to scripts as geometry.*.
    static bool immediate(const Operator&);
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
    std::shared_ptr<const std::vector<Loss>> losses;  // Null when nothing was lost.
    std::shared_ptr<const Value> drawn{};  // The value with levels of detail, when addLevels() gave it some.
    const std::shared_ptr<const Value>& shown() const noexcept { return drawn ? drawn : value; }
    [[nodiscard]] Status publish(std::string key, Output& output) const;
    std::string_view kind() const noexcept { return value ? valueKind(*value) : "unknown"; }
};

// Static content as a released project keeps it. Without a value the node is evaluated when the game
// loads, which a compressed sound is better off with; otherwise the node only says what it is.
struct Packed {
    Node node;
    std::uint64_t fingerprint{};
    std::shared_ptr<const Value> value;
};

// One namespace per module or author object. Failed updates retain the last
// complete set. Shared results are immutable and can outlive the graph. The limit
// bounds the memory of all products together.
class Graph {
public:
    explicit Graph(std::string scope, ByteLimit limit = {std::size_t(1) << 30})
        : scope_(std::move(scope)), limit_(limit) {}
    [[nodiscard]] Status update(const Registry&, std::span<const Node>, std::uint64_t sessionSeed = 0,
                                base::Tick tick = {}, FileReader reader = {});
    // Starts from what another graph made, so the next update repeats none of its work.
    void reuse(const Graph& other) { products_ = other.products_; }
    // Nodes with these keys are not evaluated: this is their product. The caller keeps the list alive.
    void provide(std::span<const Packed> packed);
    const auto& products() const { return products_; }
    // Gives static models that are drawn levels of detail; what is made from them still starts from the models as they are.
    void addLevels();
    std::size_t provided() const noexcept { return used_; }  // By the last update.
    std::size_t evaluated() const noexcept { return evaluated_; }
    std::size_t cached() const noexcept { return cached_; }
    std::size_t evaluatedByLifetime(Lifetime l) const noexcept { return evaluatedByLifetime_[std::size_t(l)]; }
private:
    std::string scope_;
    ByteLimit limit_;
    std::map<std::string, Product> products_;
    std::map<std::string_view, const Packed*> provided_;
    std::size_t used_{};
    std::size_t evaluated_{};
    std::size_t cached_{};
    std::array<std::size_t, 3> evaluatedByLifetime_{};
};
}
