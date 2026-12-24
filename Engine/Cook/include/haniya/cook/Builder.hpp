#pragma once
// The build graph: nodes that turn inputs into bytes, and the builder that runs what is not in the
// cache. A node knows nothing of projects; Project.hpp makes nodes from one.
#include <haniya/cook/Store.hpp>
#include <functional>
#include <map>
#include <mutex>
#include <utility>

namespace haniya::cook {
using Values = std::vector<std::pair<std::string, std::string>>;

// The files a build reads, each once, so that all nodes see the same version of it.
class Sources {
public:
    using Reader = std::function<Result<Bytes>(std::string_view path)>;
    struct File {
        Result<Bytes> bytes;
        std::string digest;  // "absent" when it cannot be read.
    };
    explicit Sources(Reader reader) : reader_(std::move(reader)) {}
    const File& read(const std::string& path);

private:
    Reader reader_;
    std::mutex mutex_;
    std::map<std::string, std::unique_ptr<File>, std::less<>> files_;
};

// What a running node may see. Every file it asks for, found or not, becomes part of its key. Which
// files those are must follow from the node's values, its inputs and files it read before.
class Context {
public:
    Context(Sources& sources, std::vector<std::shared_ptr<const Bytes>> inputs, const std::atomic<bool>* cancel)
        : inputs(std::move(inputs)), sources_(sources), cancel_(cancel) {}
    const Result<Bytes>& read(const std::string& path);
    bool cancelled() const noexcept { return cancel_ && cancel_->load(std::memory_order_relaxed); }
    const std::vector<std::shared_ptr<const Bytes>> inputs;  // The products of Node::inputs, in order.
    const std::map<std::string, std::string>& files() const noexcept { return files_; }  // Path to digest.

private:
    Sources& sources_;
    const std::atomic<bool>* cancel_;
    std::map<std::string, std::string> files_;
};

struct Made {
    Bytes product;
    std::string note{};         // For the report, such as what an importer left out. Kept with the result.
    std::string uncacheable{};  // Why this very product must not be reused, if so.
};

struct Node {
    std::string id;              // Unique in the graph, such as "content:ground".
    std::string kind;            // "script", "generator", "content", "import", "shader" or "bake".
    std::string tool, version;   // What does the work. A new version makes everything again.
    Values params{};             // All other values the product depends on, in canonical text.
    std::uint64_t seed = 0;
    std::vector<std::string> inputs{};  // Ids of nodes whose products this one reads.
    std::string place{};         // Where the project asks for it, for people and errors. Not in the key.
    std::string uncacheable{};   // Why the node runs in every build, if it does.
    bool alone = false;          // Its tool cannot run twice at a time.
    std::function<Result<Made>(Context&)> run{};
};

enum class State { Reused, Built, Failed, Blocked, Cancelled };
std::string_view stateName(State) noexcept;

struct Outcome {
    State state = State::Cancelled;
    std::string key;             // SHA-256 over everything that decides the product.
    Values inputs;               // What the key was made of: name and value or digest, in key order.
    std::string reason;          // Why it was not reused.
    bool always = false;         // It cannot be reused by the next build either.
    std::string product;         // SHA-256 of the bytes.
    std::uint64_t bytes = 0;
    double milliseconds = 0;
    std::string note;
    std::optional<Error> error;
    std::optional<Error> cacheError;  // The product is fine but could not be kept.
};

struct Options {
    std::string platform;        // Part of every key.
    std::string quality = "release";
    unsigned jobs = 0;           // Threads; 0 is one per processor.
    const std::atomic<bool>* cancel = nullptr;
};

// What the last build of a project knew about a node, to say what has changed.
struct Known {
    std::string key;
    Values inputs;
};

class Builder {
public:
    Builder(Store& store, Sources& sources, Options options) : store_(store), sources_(sources), options_(std::move(options)) {}

    // Runs all nodes. Nodes and their inputs may come in any order, also from earlier calls. A cycle, a
    // missing input or a second node of the same id is an error before anything runs; errors of nodes
    // are in their outcomes, and nodes that do not depend on a failed one still finish.
    [[nodiscard]] Status run(std::vector<Node> nodes, const std::map<std::string, Known>& before);

    const std::map<std::string, Node>& nodes() const noexcept { return nodes_; }
    const std::map<std::string, Outcome>& outcomes() const noexcept { return outcomes_; }
    [[nodiscard]] Result<std::shared_ptr<const Bytes>> product(const std::string& id);
    // The first failure in order of ids, so that it is the same for any number of threads.
    std::optional<Error> firstError() const;

private:
    void work(const Node& node, const Known* before, Outcome& out);
    std::string recipeOf(const Node& node, Outcome& out) const;
    Store& store_;
    Sources& sources_;
    Options options_;
    std::map<std::string, Node> nodes_;
    std::map<std::string, Outcome> outcomes_;
    std::map<std::string, std::shared_ptr<const Bytes>> unsaved_;  // Products the cache could not take.
    std::pair<std::string, std::shared_ptr<const Bytes>> recent_;  // The last product found, which is often asked for next.
    std::mutex mutex_, alone_;
};
}
