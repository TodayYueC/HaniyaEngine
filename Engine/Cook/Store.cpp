#include "FileLock.hpp"
#include "Files.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <haniya/cook/Store.hpp>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <random>
#include <thread>

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
constexpr const char* layout = "v1";

std::string environment(const char* name) {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t size = 0;
    std::string out;
    if (_dupenv_s(&value, &size, name) == 0 && value) out = value;
    std::free(value);
    return out;
#else
    const char* value = std::getenv(name);
    return value ? value : "";
#endif
}

const char* folderOf(Kind kind) { return kind == Kind::Product ? "products" : kind == Kind::Result ? "results" : "inputs"; }

#ifdef _WIN32
// A process that renames a file has it open for a moment under its new name already. The C++ library
// refuses to read it then, and replaces a file that somebody else has just put there.
std::shared_ptr<const Bytes> readAll(const fs::path& file) {
    HANDLE in = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 200; ++attempt) {
        in = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (in != INVALID_HANDLE_VALUE || (GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_ACCESS_DENIED)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (in == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER size{};
    bool good = GetFileSizeEx(in, &size) != 0;
    auto bytes = std::make_shared<Bytes>(good ? std::size_t(size.QuadPart) : 0);
    for (std::size_t at = 0; good && at < bytes->size();) {
        DWORD read = 0;
        good = ReadFile(in, bytes->data() + at, DWORD(std::min<std::size_t>(bytes->size() - at, 1u << 30)), &read, nullptr) && read;
        at += read;
    }
    CloseHandle(in);
    return good ? bytes : nullptr;
}
bool rename(const fs::path& from, const fs::path& to, bool replace, std::error_code& ec) {
    const bool done = MoveFileExW(from.c_str(), to.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0) != 0;
    ec = done ? std::error_code{} : std::error_code(int(GetLastError()), std::system_category());
    return done;
}
#else
std::shared_ptr<const Bytes> readAll(const fs::path& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    if (!in) return nullptr;
    auto bytes = std::make_shared<Bytes>(std::size_t(in.tellg()));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes->data()), std::streamsize(bytes->size()))) return nullptr;
    return bytes;
}
bool rename(const fs::path& from, const fs::path& to, bool, std::error_code& ec) {
    fs::rename(from, to, ec);  // Whoever reads the file that was there keeps reading that one.
    return !ec;
}
#endif
std::string_view view(const Bytes& bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }
std::span<const std::uint8_t> span(std::string_view text) { return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}; }
}  // namespace

fs::path defaultCacheFolder() {
    if (const auto own = environment("HANIYA_CACHE"); !own.empty()) return own;
#if defined(_WIN32)
    if (const auto data = environment("LOCALAPPDATA"); !data.empty()) return fs::path(data) / "HaniyaEngine" / "Cache";
#else
    if (const auto data = environment("XDG_CACHE_HOME"); !data.empty()) return fs::path(data) / "haniya";
    if (const auto home = environment("HOME"); !home.empty()) return fs::path(home) / ".cache" / "haniya";
#endif
    return fs::temp_directory_path() / "haniya-cache";
}

struct Store::Shared {
    std::unique_ptr<FileLock> lock;
    std::mutex mutex;
    std::set<fs::path> used;
    std::atomic<std::uint64_t> next{0};
    std::string own;  // Starts the names of this object's unfinished files.
};

Store::Store(fs::path folder) : folder_(std::move(folder)), shared_(std::make_unique<Shared>()) {}
Store::~Store() = default;

Result<std::unique_ptr<Store>> Store::open(const fs::path& folder) {
    auto store = std::unique_ptr<Store>(new Store(folder));
    std::error_code ec;
    for (const char* name : {"products", "results", "inputs", "unfinished", "last"}) {
        fs::create_directories(folder / layout / name, ec);
        if (ec) return Error{ErrorCode::MissingInput, shown(folder), "the build cache cannot be created: " + reason(ec) +
                                                                           "; choose another folder with --cache or build.cache"};
    }
    // Version control never picks the cache up, wherever it is.
    if (const auto ignore = folder / ".gitignore"; !fs::exists(ignore, ec)) std::ofstream(ignore, std::ios::binary) << "*\n";
    store->shared_->lock = FileLock::open(folder / layout / "lock");
    if (!store->shared_->lock || !store->shared_->lock->share())
        return Error{ErrorCode::Locked, shown(folder), "the build cache cannot be locked; choose another folder with --cache or build.cache"};
    std::random_device random;
    store->shared_->own = base::sha256(std::to_string(random()) + "/" + std::to_string(random())).substr(0, 16);
    return store;
}

fs::path Store::pathOf(Kind kind, const std::string& name) const {
    return folder_ / layout / folderOf(kind) / name.substr(0, 2) / name;
}

void Store::use(const fs::path& file) {
    {
        std::scoped_lock guard(shared_->mutex);
        if (!shared_->used.insert(file).second) return;
    }
    std::error_code ec;  // Only decides what is reclaimed first.
    fs::last_write_time(file, fs::file_time_type::clock::now(), ec);
}

Found Store::read(const fs::path& file, const std::string& digest) {
    auto bytes = readAll(file);
    std::error_code ec;
    if (!bytes) return {fs::exists(file, ec) ? Lookup::Damaged : Lookup::Missing, nullptr};
    if (base::sha256(std::span<const std::uint8_t>(*bytes)) != digest) {
        fs::remove(file, ec);
        return {Lookup::Damaged, nullptr};
    }
    use(file);
    return {Lookup::Found, std::move(bytes)};
}

Status Store::write(const fs::path& file, std::span<const std::uint8_t> bytes, bool replace) {
    std::error_code ec;
    if (!replace && fs::exists(file, ec)) {
        use(file);
        return {};
    }
    const auto failed = [&](const std::string& why) {
        return Error{ErrorCode::MissingInput, shown(file), "the build cache cannot be written: " + why};
    };
    fs::create_directories(file.parent_path(), ec);
    const auto unfinished = folder_ / layout / "unfinished" / (shared_->own + "-" + std::to_string(shared_->next++));
    {
        std::ofstream out(unfinished, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        out.close();
        if (!out) {
            fs::remove(unfinished, ec);
            return failed("no space or no permission");
        }
    }
    // On Windows a reader in another process can hold a file for a moment that is to be replaced.
    for (int attempt = 0;; ++attempt) {
        if (rename(unfinished, file, replace, ec)) break;
        std::error_code ignored;
        if (!replace && fs::exists(file, ignored)) {  // Somebody else was faster with the same bytes.
            fs::remove(unfinished, ignored);
            break;
        }
        if (attempt == 20) {
            fs::remove(unfinished, ignored);
            return failed(reason(ec));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    use(file);
    return {};
}

Found Store::product(const std::string& digest) { return read(pathOf(Kind::Product, digest), digest); }
Status Store::addProduct(const std::string& digest, std::span<const std::uint8_t> bytes) {
    return write(pathOf(Kind::Product, digest), bytes, false);
}

// A text starts with the digest of the rest, because its name says nothing about its content.
std::optional<std::string> Store::text(Kind kind, const std::string& name, Lookup* state) {
    const auto file = pathOf(kind, name);
    const auto bytes = readAll(file);
    std::error_code ec;
    if (state) *state = bytes ? Lookup::Found : fs::exists(file, ec) ? Lookup::Damaged : Lookup::Missing;
    if (!bytes) return {};
    const auto all = view(*bytes);
    if (all.size() < 65 || all[64] != '\n' || base::sha256(all.substr(65)) != all.substr(0, 64)) {
        fs::remove(file, ec);
        if (state) *state = Lookup::Damaged;
        return {};
    }
    use(file);
    return std::string(all.substr(65));
}
Status Store::addText(Kind kind, const std::string& name, std::string_view text) {
    return write(pathOf(kind, name), span(base::sha256(text) + "\n" + std::string(text)), false);
}

std::vector<std::string> Store::list(Kind kind, const std::string& folder) {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(pathOf(kind, folder), ec))
        out.push_back(folder + "/" + base::pathText(entry.path().filename()));
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<std::string> Store::last(const std::string& name) {
    const auto bytes = readAll(folder_ / layout / "last" / name);
    return bytes ? std::optional<std::string>(view(*bytes)) : std::nullopt;
}
Status Store::setLast(const std::string& name, std::string_view text) { return write(folder_ / layout / "last" / name, span(text), true); }

Store::Reclaimed Store::reclaim(std::uint64_t limit) {
    struct File {
        fs::file_time_type time;
        fs::path path;
        std::uint64_t size;
    };
    Reclaimed out;
    std::vector<File> files;
    std::error_code ec;
    const auto measure = [&] {
        files.clear();
        out.before = 0;
        for (const char* part : {"products", "results", "inputs"})
            for (const auto& entry : fs::recursive_directory_iterator(folder_ / layout / part, ec)) {
                std::error_code gone;
                if (!entry.is_regular_file(gone)) continue;
                const auto size = entry.file_size(gone);
                const auto time = entry.last_write_time(gone);
                if (gone) continue;
                files.push_back({time, entry.path(), size});
                out.before += size;
            }
        out.after = out.before;
    };
    measure();
    if (out.before <= limit) return out;
    if (!shared_->lock->alone()) {
        out.busy = true;
        return out;
    }
    measure();  // Others may have added files before this process had the cache for itself.
    for (const auto& entry : fs::directory_iterator(folder_ / layout / "unfinished", ec)) fs::remove(entry.path(), ec);  // Of killed processes.
    std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.time != b.time ? a.time < b.time : a.path < b.path; });
    for (const auto& file : files) {
        if (out.after <= limit) break;
        if (shared_->used.contains(file.path) || !fs::remove(file.path, ec)) continue;
        out.after -= file.size;
        ++out.files;
    }
    shared_->lock->share();
    return out;
}
}
