#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include <haniya/base/Result.hpp>

namespace haniya::assets {
using base::Error;
using base::ErrorCode;
using base::Result;

// Joins a reference written inside `from` (a root-relative file) onto that file's directory.
// Both use '/' separators. "." and ".." resolve lexically; leaving the root is path.outside.
// Backslashes, drive or stream colons, empty components, NUL and components ending in a
// space or dot are value.invalid, because they mean different files on different systems.
[[nodiscard]] Result<std::string> resolve(std::string_view from, std::string_view reference);

// The only way the asset layer reads input. Every path is UTF-8, '/'-separated and relative to
// the root given at construction. Each component must match the directory entry byte for byte
// (path.case otherwise, even on case-insensitive file systems), links are path.outside, and only
// regular files are inputs. Every successful or failed lookup is recorded, in first-use order.
class SourceRoot {
public:
    static constexpr std::uint64_t defaultLimit = 256ull << 20;

    static Result<SourceRoot> open(const std::filesystem::path& root, std::uint64_t limit = defaultLimit);

    const std::filesystem::path& root() const noexcept { return root_; }
    std::uint64_t limit() const noexcept { return limit_; }

    // Size of a regular file. `path` must already be resolved (see resolve).
    [[nodiscard]] Result<std::uint64_t> size(std::string_view path);
    // Whole file, or at most `bytes` leading bytes. Files above the limit are range.invalid.
    [[nodiscard]] Result<std::string> read(std::string_view path, std::uint64_t bytes = UINT64_MAX);
    // True only for an existing regular file with exactly this spelling. Recorded as a probe.
    bool exists(std::string_view path);

    // Paths whose content was read, and paths only probed or sized, each sorted.
    const std::set<std::string>& reads() const noexcept { return reads_; }
    const std::set<std::string>& probes() const noexcept { return probes_; }

private:
    SourceRoot(std::filesystem::path root, std::uint64_t limit) : root_(std::move(root)), limit_(limit) {}
    Result<std::filesystem::path> locate(std::string_view path);
    const std::vector<std::string>& listing(const std::filesystem::path& directory);

    std::filesystem::path root_;
    std::uint64_t limit_;
    std::map<std::filesystem::path, std::vector<std::string>> listings_;
    std::set<std::string> reads_, probes_;
};
}
