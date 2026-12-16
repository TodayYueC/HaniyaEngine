#include <haniya/assets/Dependencies.hpp>
#include <algorithm>
#include <deque>
#include <set>
#include <tuple>

namespace haniya::assets {
using base::ErrorCode;
namespace {
std::string at(const std::string& from, const std::string& field) {
    if (field.empty()) return from;
    return from.empty() ? field : from + "#" + field;
}

template<class Next>
std::vector<std::string> walk(std::string_view start, Next&& next) {
    std::set<std::string> seen;
    std::deque<std::string> queue{std::string(start)};
    while (!queue.empty()) {
        const auto current = std::move(queue.front());
        queue.pop_front();
        next(current, [&](const std::string& other) {
            if (other != start && seen.insert(other).second) queue.push_back(other);
        });
    }
    return {seen.begin(), seen.end()};
}
}

Graph collect(SourceRoot& source, const Importers& importers, std::span<const Entry> entries) {
    Graph graph;
    graph.entries.assign(entries.begin(), entries.end());
    std::set<std::string> queued;
    std::deque<std::string> queue;
    auto fail = [&](ErrorCode code, std::string path, std::string message) {
        graph.errors.push_back({code, std::move(path), std::move(message)});
    };
    auto follow = [&](const std::string& from, const std::string& field, std::string_view uri,
                      std::optional<Kind> expected, std::optional<std::uint64_t> bytes) {
        const auto where = at(from, field);
        auto resolved = resolve(from, uri);
        if (auto* error = std::get_if<Error>(&resolved)) {
            fail(error->code, where, error->message);
            return;
        }
        const auto& path = std::get<std::string>(resolved);
        const auto* importer = importers.find(path);
        if (!importer) {
            fail(ErrorCode::Unsupported, where, "no importer for " + path);
            return;
        }
        if (expected && importer->kind() != *expected) {
            fail(ErrorCode::InvalidValue, where, path + " is " + std::string(kindName(importer->kind())) +
                 ", expected " + std::string(kindName(*expected)));
            return;
        }
        // The edge stays even when the target is unreadable, so the reverse index can say who
        // is affected by a missing input.
        if (!from.empty()) graph.edges.push_back({from, field, path, expected.value_or(importer->kind())});
        auto size = source.size(path);
        if (auto* error = std::get_if<Error>(&size)) {
            fail(error->code, where, path + ": " + error->message);
            return;
        }
        if (bytes && std::get<std::uint64_t>(size) < *bytes) {
            fail(ErrorCode::OutOfRange, where, path + " has " + std::to_string(std::get<std::uint64_t>(size)) +
                 " bytes, fewer than the " + std::to_string(*bytes) + " required");
            return;
        }
        if (queued.insert(path).second) queue.push_back(path);
    };
    for (const auto& entry : entries) follow(entry.from, entry.field, entry.uri, entry.kind, {});

    while (!queue.empty()) {
        const auto path = std::move(queue.front());
        queue.pop_front();
        const auto* importer = importers.find(path);
        auto bytes = source.read(path, importer->head() ? importer->head() : UINT64_MAX);
        if (auto* error = std::get_if<Error>(&bytes)) {
            fail(error->code, path, error->message);
            continue;
        }
        auto scanned = importer->scan(std::get<std::string>(bytes));
        if (auto* error = std::get_if<Error>(&scanned)) {
            fail(error->code, at(path, error->path), error->message);
            continue;
        }
        auto& scan = std::get<Scan>(scanned);
        Node node{path, importer->kind(), std::string(importer->name()), importer->version(),
                  std::get<std::uint64_t>(source.size(path)), scan.subresources, {}, {}, {}};
        if (const auto sidecar = metaPath(path); source.exists(sidecar)) {
            auto text = source.read(sidecar);
            auto meta = std::holds_alternative<Error>(text) ? Result<Meta>(std::get<Error>(text))
                                                            : decodeMeta(std::get<std::string>(text), sidecar);
            if (auto* error = std::get_if<Error>(&meta)) {
                fail(error->code, sidecar, error->message);
            } else {
                auto& value = std::get<Meta>(meta);
                if (value.importer != importer->name())
                    fail(ErrorCode::Conflict, sidecar, "metadata names importer " + value.importer + ", but " +
                         std::string(importer->name()) + " reads " + path);
                std::set<std::string> keys;
                for (const auto& part : node.subresources) {
                    keys.insert(part.key);
                    if (!value.subresources.contains(part.key)) node.unmapped.push_back(part.key);
                }
                for (const auto& [key, id] : value.subresources)
                    if (!keys.contains(key)) node.stale.push_back(key);
                node.meta = std::move(value);
            }
        }
        for (const auto& reference : scan.references) follow(path, reference.field, reference.uri, reference.kind, reference.bytes);
        graph.nodes.emplace(path, std::move(node));
    }
    std::sort(graph.edges.begin(), graph.edges.end());
    std::sort(graph.errors.begin(), graph.errors.end(), [](const Error& a, const Error& b) {
        return std::tie(a.path, a.message) < std::tie(b.path, b.message);
    });
    return graph;
}

Graph collect(SourceRoot& source, const Importers& importers, std::string_view file) {
    const Entry entry{{}, "entry", std::string(file), {}};
    return collect(source, importers, std::span<const Entry>(&entry, 1));
}

std::vector<std::string> Graph::files() const {
    std::vector<std::string> out;
    for (const auto& [path, node] : nodes) out.push_back(path);
    return out;
}

std::vector<std::string> Graph::files(Kind kind) const {
    std::vector<std::string> out;
    for (const auto& [path, node] : nodes)
        if (node.kind == kind) out.push_back(path);
    return out;
}

std::vector<std::string> Graph::metadata() const {
    std::vector<std::string> out;
    for (const auto& [path, node] : nodes)
        if (node.meta) out.push_back(metaPath(path));
    return out;
}

std::vector<Edge> Graph::referrers(std::string_view path) const {
    std::vector<Edge> out;
    for (const auto& edge : edges)
        if (edge.to == path) out.push_back(edge);
    return out;
}

std::vector<Edge> Graph::references(std::string_view path) const {
    std::vector<Edge> out;
    for (const auto& edge : edges)
        if (edge.from == path) out.push_back(edge);
    return out;
}

std::vector<std::string> Graph::closure(std::string_view path) const {
    return walk(path, [&](const std::string& current, auto&& add) {
        for (const auto& edge : edges)
            if (edge.from == current) add(edge.to);
    });
}

std::vector<std::string> Graph::dependents(std::string_view path) const {
    return walk(path, [&](const std::string& current, auto&& add) {
        for (const auto& edge : edges)
            if (edge.to == current) add(edge.from);
    });
}
}
