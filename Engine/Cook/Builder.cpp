#include <haniya/base/Sha256.hpp>
#include <haniya/cook/Builder.hpp>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <thread>

namespace haniya::cook {
namespace {
constexpr const char* keyFormat = "haniya build key 1";

std::string keyOf(const std::string& recipe, const std::map<std::string, std::string>& files) {
    base::Sha256 sum;
    sum.text(keyFormat).text(recipe).u64(files.size());
    for (const auto& [path, digest] : files) sum.text(path).text(digest);
    return sum.hex();
}

// Why nothing could be reused, by comparing with what the last build knew.
std::string explain(const Values& now, const Known* before) {
    if (!before) return "first build";
    std::map<std::string, std::string> old(before->inputs.begin(), before->inputs.end());
    std::string out;
    const auto say = [&](const std::string& what) { out += (out.empty() ? "" : "; ") + what; };
    const auto brief = [](const std::string& value) { return value.size() > 80 ? value.substr(0, 77) + "..." : value; };
    for (const auto& [name, value] : now) {
        const auto it = old.find(name);
        if (it == old.end()) say(name + " is new");
        else if (it->second != value) {
            // Digests say nothing to a reader; other values do.
            const bool digests = name.starts_with("file ") || name.starts_with("input ") || (value.size() == 64 && it->second.size() == 64);
            if (value == "absent") say(name + " is gone");
            else if (it->second == "absent") say(name + " exists now");
            else say(digests ? name + " changed" : name + " changed from " + brief(it->second) + " to " + brief(value));
        }
        if (it != old.end()) old.erase(it);
    }
    for (const auto& [name, value] : old) say(name + " is no longer used");
    return out;
}

struct Entry {
    std::string product, note;
    std::uint64_t bytes = 0;
};
// "<digest> <size>\n<note>"
std::string write(const Entry& entry) { return entry.product + " " + std::to_string(entry.bytes) + "\n" + entry.note; }
Entry readEntry(const std::string& text) {
    const auto line = text.find('\n');
    return {text.substr(0, 64), text.substr(line + 1), std::stoull(text.substr(65, line - 65))};
}
std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at < text.size();) {
        const auto end = text.find('\n', at);
        out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}
}  // namespace

std::string_view stateName(State state) noexcept {
    switch (state) {
    case State::Reused: return "reused";
    case State::Built: return "built";
    case State::Failed: return "failed";
    case State::Blocked: return "blocked";
    case State::Cancelled: return "cancelled";
    }
    return "unknown";
}

const Sources::File& Sources::read(const std::string& path) {
    {
        std::scoped_lock guard(mutex_);
        if (const auto it = files_.find(path); it != files_.end()) return *it->second;
    }
    auto file = std::make_unique<File>(File{reader_(path), "absent"});
    if (const auto* bytes = std::get_if<Bytes>(&file->bytes)) file->digest = base::sha256(std::span<const std::uint8_t>(*bytes));
    std::scoped_lock guard(mutex_);
    return *files_.emplace(path, std::move(file)).first->second;
}

const Result<Bytes>& Context::read(const std::string& path) {
    const auto& file = sources_.read(path);
    files_.emplace(path, file.digest);
    return file.bytes;
}

std::string Builder::recipeOf(const Node& node, Outcome& out) const {
    out.inputs = {{"tool", node.tool}, {"version", node.version}, {"platform", options_.platform}, {"quality", options_.quality},
                  {"seed", std::to_string(node.seed)}};
    for (const auto& [name, value] : node.params) out.inputs.emplace_back("param " + name, value);
    for (std::size_t i = 0; i < node.inputs.size(); ++i)
        out.inputs.emplace_back("input " + std::to_string(i + 1) + " " + node.inputs[i], outcomes_.at(node.inputs[i]).product);
    base::Sha256 sum;
    sum.text(keyFormat).text(node.kind).text(node.tool).text(node.version).text(options_.platform).text(options_.quality).u64(node.seed);
    sum.u64(node.params.size());
    for (const auto& [name, value] : node.params) sum.text(name).text(value);
    sum.u64(node.inputs.size());  // By what they are, not by their names: a renamed input changes nothing.
    for (const auto& input : node.inputs) sum.text(outcomes_.at(input).product);
    return sum.hex();
}

void Builder::work(const Node& node, const Known* before, Outcome& out) {
    std::string recipe;
    {
        std::scoped_lock guard(mutex_);
        recipe = recipeOf(node, out);
    }
    const auto withFiles = [&](const std::map<std::string, std::string>& files) {
        auto all = out.inputs;
        for (const auto& [path, digest] : files) all.emplace_back("file " + path, digest);
        return all;
    };
    // Which files a node reads is known only from having run it, so the cache keeps such lists. A list
    // counts while its files still give a key with a result.
    auto damaged = Lookup::Missing;
    std::string missing;
    if (node.uncacheable.empty()) {
        for (const auto& name : store_.list(Kind::Inputs, recipe)) {
            const auto list = store_.text(Kind::Inputs, name, &damaged);
            if (!list) continue;
            std::map<std::string, std::string> files;
            for (auto& path : lines(*list)) files.emplace(path, sources_.read(path).digest);
            const auto key = keyOf(recipe, files);
            auto state = Lookup::Missing;
            const auto text = store_.text(Kind::Result, key, &state);
            if (state == Lookup::Damaged) damaged = state;
            if (!text) continue;
            const auto entry = readEntry(*text);
            const auto found = store_.product(entry.product);
            if (found.state != Lookup::Found) {
                missing = found.state == Lookup::Damaged ? "the product in the cache was damaged" : "the product is no longer in the cache";
                continue;
            }
            out.state = State::Reused;
            out.key = key;
            out.inputs = withFiles(files);
            out.product = entry.product;
            out.bytes = entry.bytes;
            out.note = entry.note;
            std::scoped_lock guard(mutex_);
            recent_ = {entry.product, found.bytes};
            return;
        }
    }
    Context context(sources_, [&] {
        std::vector<std::shared_ptr<const Bytes>> inputs;
        for (const auto& id : node.inputs) {
            auto bytes = product(id);
            if (auto* error = std::get_if<Error>(&bytes)) {
                out.error = *error;
                break;
            }
            inputs.push_back(std::get<0>(std::move(bytes)));
        }
        return inputs;
    }(), options_.cancel);
    out.state = State::Failed;
    if (out.error) return;
    const auto started = std::chrono::steady_clock::now();
    Result<Made> result = Error{ErrorCode::Unknown, node.id, {}};
    try {
        std::unique_lock<std::mutex> guard(alone_, std::defer_lock);
        if (node.alone) guard.lock();
        result = node.run(context);
    } catch (const std::exception& e) {
        result = Error{ErrorCode::Exhausted, node.place.empty() ? node.id : node.place, e.what()};
    }
    out.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    out.inputs = withFiles(context.files());
    out.key = keyOf(recipe, context.files());
    out.reason = !node.uncacheable.empty() ? node.uncacheable : !missing.empty() ? missing
               : damaged == Lookup::Damaged ? "its entry in the cache was damaged" : explain(out.inputs, before);
    if (out.reason.empty()) out.reason = "its result is not in this cache";
    if (auto* error = std::get_if<Error>(&result)) {
        if (context.cancelled()) out.state = State::Cancelled;
        else out.error = *error;
        return;
    }
    auto& made = std::get<Made>(result);
    out.state = State::Built;
    out.product = base::sha256(std::span<const std::uint8_t>(made.product));
    out.bytes = made.product.size();
    out.note = made.note;
    if (!made.uncacheable.empty()) out.reason = made.uncacheable;
    out.always = !node.uncacheable.empty() || !made.uncacheable.empty();
    // The product goes first and the list of files last, so that whatever is found leads to something whole.
    std::string paths;
    for (const auto& [path, digest] : context.files()) paths += path + "\n";
    out.cacheError = store_.addProduct(out.product, made.product);
    if (!out.cacheError && node.uncacheable.empty() && made.uncacheable.empty()) {
        out.cacheError = store_.addText(Kind::Result, out.key, write({out.product, made.note, out.bytes}));
        if (!out.cacheError) out.cacheError = store_.addText(Kind::Inputs, recipe + "/" + base::sha256(paths), paths);
    }
    if (out.cacheError) {
        std::scoped_lock guard(mutex_);
        unsaved_[node.id] = std::make_shared<const Bytes>(std::move(made.product));
    }
}

Status Builder::run(std::vector<Node> added, const std::map<std::string, Known>& before) {
    std::vector<std::string> ids;
    for (auto& node : added) {
        ids.push_back(node.id);
        if (nodes_.contains(node.id)) return Error{ErrorCode::Conflict, node.place.empty() ? node.id : node.place, "the build has two nodes named " + node.id};
        nodes_.emplace(node.id, std::move(node));
    }
    std::sort(ids.begin(), ids.end());
    const auto placeOf = [](const Node& node) { return node.place.empty() ? node.id : node.place + " " + node.id; };
    std::map<std::string, std::vector<std::string>> readers;
    std::map<std::string, std::size_t> waiting;
    for (const auto& id : ids) {
        const auto& node = nodes_.at(id);
        waiting[id] = 0;
        for (const auto& input : node.inputs) {
            if (!nodes_.contains(input)) return Error{ErrorCode::Undeclared, placeOf(node), "missing input " + input};
            if (outcomes_.contains(input)) continue;  // Of an earlier call.
            readers[input].push_back(id);
            ++waiting[id];
        }
    }
    // Take away what can run until nothing is left; what is left holds a cycle.
    auto left = waiting;
    std::vector<std::string> open;
    for (const auto& [id, count] : left) if (!count) open.push_back(id);
    while (!open.empty()) {
        const auto id = std::move(open.back());
        open.pop_back();
        for (const auto& reader : readers[id]) if (!--left[reader]) open.push_back(reader);
        left.erase(id);
    }
    if (!left.empty()) {
        std::vector<std::string> path{left.begin()->first};
        for (;;) {
            const auto& node = nodes_.at(path.back());
            const auto next = *std::find_if(node.inputs.begin(), node.inputs.end(), [&](const auto& input) { return left.contains(input); });
            const auto first = std::size_t(std::find(path.begin(), path.end(), next) - path.begin());
            path.push_back(next);
            if (first == path.size() - 1) continue;
            std::string ring;
            for (auto i = first; i < path.size(); ++i) ring += (i == first ? "" : " -> ") + path[i];
            return Error{ErrorCode::Cycle, placeOf(nodes_.at(next)), ring};
        }
    }

    std::map<std::string, Outcome> done;
    std::set<std::string> ready;
    for (const auto& [id, count] : waiting) if (!count) ready.insert(id);
    std::map<std::string, std::vector<std::string>> sameWork;  // Nodes that wait for one with the same recipe.
    std::condition_variable changed;
    std::size_t remaining = ids.size();
    const auto finish = [&](const std::string& id, Outcome outcome) {  // With mutex_ held.
        const bool usable = outcome.state == State::Built || outcome.state == State::Reused;
        outcomes_[id] = std::move(outcome);
        --remaining;
        std::vector<std::string> blocked;
        for (const auto& reader : readers[id]) {
            --waiting[reader];
            if (outcomes_.contains(reader)) continue;
            if (!usable) blocked.push_back(reader);
            else if (!waiting[reader]) ready.insert(reader);
        }
        return blocked;
    };
    const auto settle = [&](const std::string& id, Outcome outcome) {
        std::vector<std::string> todo = finish(id, std::move(outcome));
        const auto cancelled = options_.cancel && options_.cancel->load();
        while (!todo.empty()) {
            const auto next = std::move(todo.back());
            todo.pop_back();
            if (outcomes_.contains(next)) continue;
            Outcome out;
            out.state = cancelled ? State::Cancelled : State::Blocked;
            out.reason = "needs " + id;
            for (auto& more : finish(next, std::move(out))) todo.push_back(std::move(more));
        }
        changed.notify_all();
    };
    const auto worker = [&] {
        std::unique_lock guard(mutex_);
        while (remaining) {
            if (ready.empty()) {
                changed.wait(guard);
                continue;
            }
            const auto id = *ready.begin();
            ready.erase(ready.begin());
            const auto& node = nodes_.at(id);
            if (options_.cancel && options_.cancel->load()) {
                settle(id, {});
                continue;
            }
            const auto broken = std::find_if(node.inputs.begin(), node.inputs.end(), [&](const auto& input) { return outcomes_.at(input).product.empty(); });
            if (broken != node.inputs.end()) {  // Failed in an earlier call.
                Outcome out;
                out.state = State::Blocked;
                out.reason = "needs " + *broken;
                settle(id, std::move(out));
                continue;
            }
            // Two nodes that make the same thing: the second takes it from the cache when the first is done.
            Outcome probe;
            const auto recipe = recipeOf(node, probe);
            if (auto [it, first] = sameWork.try_emplace(recipe); !first) {
                it->second.push_back(id);
                continue;
            }
            guard.unlock();
            Outcome out;
            const auto known = before.find(id);
            work(node, known == before.end() ? nullptr : &known->second, out);
            guard.lock();
            settle(id, std::move(out));
            const auto same = sameWork.extract(recipe);
            ready.insert(same.mapped().begin(), same.mapped().end());
            changed.notify_all();
        }
        changed.notify_all();
    };
    const auto threads = std::min<std::size_t>(options_.jobs ? options_.jobs : std::max(1u, std::thread::hardware_concurrency()), ids.size());
    std::vector<std::thread> pool;
    for (std::size_t i = 1; i < threads; ++i) pool.emplace_back(worker);
    worker();
    for (auto& thread : pool) thread.join();
    return {};
}

Result<std::shared_ptr<const Bytes>> Builder::product(const std::string& id) {
    std::string digest;
    {
        std::scoped_lock guard(mutex_);
        if (const auto it = unsaved_.find(id); it != unsaved_.end()) return it->second;
        digest = outcomes_.at(id).product;
        if (recent_.first == digest && recent_.second) return recent_.second;
    }
    auto found = store_.product(digest);
    if (found.state != Lookup::Found)
        return Error{ErrorCode::Corrupt, id, "its product was lost or damaged while the build ran; build again"};
    return found.bytes;
}

std::optional<Error> Builder::firstError() const {
    for (const auto& [id, outcome] : outcomes_)
        if (outcome.error) return outcome.error;
    return {};
}
}
