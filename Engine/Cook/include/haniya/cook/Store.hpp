#pragma once
// The build cache on disk. Nothing in it changes once written: products are named by the SHA-256 of
// their bytes and results by their build key. Files appear whole or not at all, are checked whenever
// they are read, and any number of processes may use one cache at a time.
#include <haniya/base/Result.hpp>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::cook {
using base::Error;
using base::ErrorCode;
using Status = std::optional<Error>;
template<class T> using Result = base::Result<T>;
using Bytes = std::vector<std::uint8_t>;

inline constexpr std::uint64_t defaultCacheMiB = 32 * 1024;

// The cache every project of this user shares, unless a project or a command names another.
std::filesystem::path defaultCacheFolder();

enum class Kind { Product, Result, Inputs };
enum class Lookup { Found, Missing, Damaged };
struct Found {
    Lookup state = Lookup::Missing;
    std::shared_ptr<const Bytes> bytes;  // Set when found.
};

class Store {
public:
    // Creates the folder when needed. Waits while another process reclaims space.
    static Result<std::unique_ptr<Store>> open(const std::filesystem::path& folder);
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    // A damaged file is removed, so that the next write replaces it.
    Found product(const std::string& digest);
    [[nodiscard]] Status addProduct(const std::string& digest, std::span<const std::uint8_t> bytes);
    // Small texts by a name made of hexadecimal digits: what a build key gave, which files a recipe read.
    std::optional<std::string> text(Kind, const std::string& name, Lookup* state = nullptr);
    [[nodiscard]] Status addText(Kind, const std::string& name, std::string_view text);
    std::vector<std::string> list(Kind, const std::string& folder);  // Names below "<folder>/".

    // The one file here that does change: the report of the last build, by project folder.
    std::optional<std::string> last(const std::string& name);
    [[nodiscard]] Status setLast(const std::string& name, std::string_view text);

    struct Reclaimed {
        bool busy = false;  // Another process uses the cache, so nothing was removed.
        std::uint64_t before{}, after{}, files{};
    };
    // Removes what was used longest ago until at most `limit` bytes are left. Whatever this object read
    // or wrote stays, and so does everything while another process has the cache open.
    Reclaimed reclaim(std::uint64_t limit);
    const std::filesystem::path& folder() const noexcept { return folder_; }

private:
    struct Shared;
    explicit Store(std::filesystem::path folder);
    std::filesystem::path pathOf(Kind, const std::string& name) const;
    Found read(const std::filesystem::path&, const std::string& digest);
    Status write(const std::filesystem::path&, std::span<const std::uint8_t>, bool replace);
    void use(const std::filesystem::path&);
    std::filesystem::path folder_;
    std::unique_ptr<Shared> shared_;
};
}
