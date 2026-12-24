#include "Internal.hpp"
#include <haniya/base/Digest.hpp>
#include <haniya/base/Paths.hpp>
#include <fstream>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace haniya::extensions {
namespace {
namespace fs = std::filesystem;

bool isCleanRel(std::string_view rel) {
    if (rel.empty() || rel.size() > 512) return false;
    if (rel.front() == '/' || rel.back() == '/') return false;
    if (rel.find('\0') != std::string_view::npos || rel.find('\\') != std::string_view::npos) return false;
    if (rel.find(':') != std::string_view::npos) return false;
    std::size_t pos = 0;
    while (pos <= rel.size()) {
        const auto slash = rel.find('/', pos);
        const auto seg = rel.substr(pos, slash == std::string_view::npos ? rel.size() - pos : slash - pos);
        if (seg.empty() || seg == "." || seg == "..") return false;
        if (slash == std::string_view::npos) break;
        pos = slash + 1;
    }
    return true;
}

bool insideRoot(const fs::path& root, const fs::path& target) {
    std::error_code ec;
    const auto cr = fs::weakly_canonical(root, ec);
    if (ec) return false;
    const auto ct = fs::weakly_canonical(target, ec);
    if (ec) return false;
    auto ri = cr.begin(), ti = ct.begin();
    for (; ri != cr.end(); ++ri, ++ti) {
        if (ti == ct.end() || *ri != *ti) return false;
    }
    return true;
}

Result<fs::path> resolveLibraryPath(const fs::path& root, std::string_view relPath) {
    if (!isCleanRel(relPath))
        return Error{ErrorCode::OutsideRoot, std::string(relPath), "extension path must be clean and root-relative"};
    std::error_code ec;
    const fs::path base = root / base::pathOf(relPath);
    std::vector<fs::path> candidates;
    candidates.push_back(base);
    if (!base.has_extension()) {
#ifdef _WIN32
        candidates.push_back(fs::path(base.native() + L".dll"));
#else
        candidates.push_back(fs::path(base.string() + ".so"));
        candidates.push_back(base.parent_path() / ("lib" + base.filename().string() + ".so"));
#endif
    }
    for (const auto& c : candidates) {
        if (fs::is_regular_file(c, ec)) {
            if (!insideRoot(root, c))
                return Error{ErrorCode::OutsideRoot, std::string(relPath), "extension resolves outside project root"};
            return fs::weakly_canonical(c, ec);
        }
    }
    return Error{ErrorCode::MissingInput, std::string(relPath), "extension binary not found"};
}

Result<std::string> digestFile(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return Error{ErrorCode::MissingInput, base::pathText(file), "cannot read extension binary"};
    base::Hasher h;
    char buf[8192];
    while (in) {
        in.read(buf, sizeof(buf));
        const auto got = in.gcount();
        if (got > 0) h.text({buf, static_cast<std::size_t>(got)});
    }
    return base::hex(h.value());
}
}  // namespace

DynamicLib::~DynamicLib() { close(); }

DynamicLib::DynamicLib(DynamicLib&& other) noexcept
    : handle(other.handle), path(std::move(other.path)), file(std::move(other.file)), digest(std::move(other.digest)) {
    other.handle = nullptr;
}

DynamicLib& DynamicLib::operator=(DynamicLib&& other) noexcept {
    if (this != &other) {
        close();
        handle = other.handle;
        path = std::move(other.path);
        file = std::move(other.file);
        digest = std::move(other.digest);
        other.handle = nullptr;
    }
    return *this;
}

void DynamicLib::close() noexcept {
    if (!handle) return;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
    handle = nullptr;
}

void* DynamicLib::symbol(const char* name) const noexcept {
    if (!handle || !name) return nullptr;
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle), name));
#else
    return dlsym(handle, name);
#endif
}

Result<DynamicLib> DynamicLib::open(const fs::path& projectRoot, std::string_view relPath) {
    auto resolved = resolveLibraryPath(projectRoot, relPath);
    if (auto* err = std::get_if<Error>(&resolved)) return *err;
    const fs::path full = std::get<fs::path>(std::move(resolved));

    auto dig = digestFile(full);
    if (auto* err = std::get_if<Error>(&dig)) return *err;

    DynamicLib lib;
    lib.path = std::string(relPath);
    std::error_code ec;
    lib.file = base::pathText(fs::relative(full, fs::weakly_canonical(projectRoot, ec), ec));
    lib.digest = std::get<std::string>(std::move(dig));
#ifdef _WIN32
    HMODULE mod = LoadLibraryW(full.c_str());
    if (!mod) {
        const DWORD code = GetLastError();
        return Error{ErrorCode::Corrupt, std::string(relPath),
                     "LoadLibraryW failed (win32 error " + std::to_string(code) + ")"};
    }
    lib.handle = static_cast<void*>(mod);
#else
    void* mod = dlopen(full.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!mod) {
        const char* msg = dlerror();
        return Error{ErrorCode::Corrupt, std::string(relPath),
                     std::string("dlopen failed: ") + (msg ? msg : "unknown error")};
    }
    lib.handle = mod;
#endif
    return lib;
}

Result<std::shared_ptr<const void>> exportOf(const fs::path& projectRoot, std::string_view relPath, const char* name) {
    auto opened = DynamicLib::open(projectRoot, relPath);
    if (auto* err = std::get_if<Error>(&opened)) return *err;
    auto library = std::make_shared<DynamicLib>(std::get<DynamicLib>(std::move(opened)));
    const void* const symbol = library->symbol(name);
    if (!symbol) return Error{ErrorCode::Corrupt, std::string(relPath), std::string("exports no ") + name};
    return std::shared_ptr<const void>(std::move(library), symbol);
}

Error mapExtError(int32_t code, std::string_view path, std::string_view msg) {
    ErrorCode ec = ErrorCode::Script;
    switch (code) {
    case HANIYA_EXT_INVALID_VALUE: ec = ErrorCode::InvalidValue; break;
    case HANIYA_EXT_OUT_OF_RANGE: ec = ErrorCode::OutOfRange; break;
    case HANIYA_EXT_MISSING: ec = ErrorCode::MissingInput; break;
    case HANIYA_EXT_UNSUPPORTED: ec = ErrorCode::Unsupported; break;
    case HANIYA_EXT_CONFLICT: ec = ErrorCode::Conflict; break;
    case HANIYA_EXT_UNDECLARED: ec = ErrorCode::Undeclared; break;
    case HANIYA_EXT_CORRUPT: ec = ErrorCode::Corrupt; break;
    default: ec = ErrorCode::Script; break;
    }
    return Error{ec, std::string(path), msg.empty() ? "extension error" : std::string(msg)};
}

}  // namespace haniya::extensions
