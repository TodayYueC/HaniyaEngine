#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <haniya/assets/Importer.hpp>
#include <haniya/base/Id.hpp>

namespace haniya::assets {
using base::AssetId;

// Source metadata, kept next to the source as "<file>.meta". It holds what the source itself
// cannot: a stable identity, the importer that owns it, import settings (units, axes, preset,
// origin tool, licence, ...) and the stable ID of every subresource.
struct Meta {
    AssetId id;
    std::string importer;
    std::uint32_t version{};
    std::map<std::string, std::string> settings;     // keys [a-z0-9._-]+
    std::map<std::string, AssetId> subresources;     // Subresource::key -> stable ID
};

inline constexpr std::string_view metaSuffix = ".meta";
inline std::string metaPath(std::string_view source) { return std::string(source) + std::string(metaSuffix); }

// Canonical text: header, id, importer, then sorted settings and subresources. Keys and values
// are percent-escaped, so names may hold spaces or any byte. encode(decode(x)) == x for
// canonical input; decode rejects unknown lines, duplicates and malformed IDs with the line.
std::string encodeMeta(const Meta&);
[[nodiscard]] Result<Meta> decodeMeta(std::string_view text, const std::string& path);

using IdSource = std::function<AssetId()>;
IdSource randomIds();

// Maps a fresh scan onto existing metadata. Existing IDs are kept for keys still present;
// new keys receive IDs from `ids`; keys no longer present are reported, not silently reused.
// With no previous metadata a new asset ID is issued. The importer name and version follow
// the importer that scanned the file.
struct Reconciled {
    Meta meta;
    std::vector<std::string> added, removed;
    bool created{};
};
Reconciled reconcile(const std::optional<Meta>& previous, const Importer&, const Scan&, const IdSource& ids);
}
