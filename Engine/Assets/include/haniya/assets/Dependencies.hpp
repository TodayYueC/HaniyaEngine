#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <haniya/assets/Importer.hpp>
#include <haniya/assets/Meta.hpp>
#include <haniya/assets/Sources.hpp>

namespace haniya::assets {
// Where a reference comes from. `from` is the root-relative file holding it, or the name a
// host gives an in-memory document (an unsaved scene); `field` locates it inside. An entry
// with an empty `from` names a root-relative file directly and adds no edge. Without `kind`
// any importer is accepted.
struct Entry {
    std::string from;
    std::string field;
    std::string uri;
    std::optional<Kind> kind{};
};

// A resolved reference: from/field -> to, with the kind the referrer expects.
struct Edge {
    std::string from;
    std::string field;
    std::string to;
    Kind kind;
    auto operator<=>(const Edge&) const = default;
};

struct Node {
    std::string path;
    Kind kind;
    std::string importer;
    std::uint32_t version{};
    std::uint64_t bytes{};
    std::vector<Subresource> subresources;
    std::optional<Meta> meta;              // from "<path>.meta" when present and valid
    std::vector<std::string> unmapped;     // subresources without an ID in meta
    std::vector<std::string> stale;        // IDs in meta whose subresource is gone
};

// The dependency result every consumer shares: asset checks, template copies and packages.
// Errors do not stop the walk; every unreachable or invalid input is reported once per
// referring field, sorted by path.
struct Graph {
    std::vector<Entry> entries;
    std::map<std::string, Node> nodes;     // every input file that was scanned, by path
    std::vector<Edge> edges;               // sorted
    std::vector<Error> errors;             // sorted by path, then message

    bool ok() const noexcept { return errors.empty(); }
    // Every input file, sorted; the documents behind in-memory entries are not included.
    std::vector<std::string> files() const;
    std::vector<std::string> files(Kind) const;
    // Existing "<file>.meta" sidecars, sorted. Source metadata, never packaged for players.
    std::vector<std::string> metadata() const;

    // Reverse index: every reference that names `path`, sorted. Forward: references held by it.
    std::vector<Edge> referrers(std::string_view path) const;
    std::vector<Edge> references(std::string_view path) const;
    // Transitive inputs of `path`, excluding itself; transitive referrers, including entries'
    // documents, excluding itself. Both sorted.
    std::vector<std::string> closure(std::string_view path) const;
    std::vector<std::string> dependents(std::string_view path) const;
};

// Walks entries and everything they reach. Each file is scanned once by the importer its
// extension selects. A file whose importer kind differs from what a referrer expects is
// value.invalid at that referrer. A buffer shorter than the referrer requires is range.invalid.
Graph collect(SourceRoot&, const Importers&, std::span<const Entry> entries);
// One root-relative file, recorded as entry field "entry".
Graph collect(SourceRoot&, const Importers&, std::string_view file);
}
