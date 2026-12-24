#include "Files.hpp"
#include <haniya/base/Paths.hpp>
#include <chrono>
#include <cstdlib>
#include <thread>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
fs::path beside(fs::path path, const char* what) {
    path += std::string(".haniya-") + what;
    return path;
}
// A virus scanner may look at files after they were written: at programs for a second or more.
bool move(const fs::path& from, const fs::path& to, std::error_code& ec) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    for (;;) {
        fs::rename(from, to, ec);
        if (!ec) return true;
        if (ec == std::errc::no_such_file_or_directory || std::chrono::steady_clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
base::Error failed(const fs::path& path, const std::error_code& ec) {
    return {base::ErrorCode::MissingInput, shown(path), "cannot be replaced: " + reason(ec) + "; the earlier release was kept. Close what uses it and build again"};
}
}  // namespace

std::string shown(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

std::string environment(const std::string& name) {
#ifdef _WIN32
    const auto wide = base::pathOf(name).wstring();
    std::wstring value(GetEnvironmentVariableW(wide.c_str(), nullptr, 0), L'\0');
    if (!value.empty()) value.resize(GetEnvironmentVariableW(wide.c_str(), value.data(), DWORD(value.size())));
    const auto text = fs::path(value).u8string();
    return {text.begin(), text.end()};
#else
    const char* const value = std::getenv(name.c_str());
    return value ? value : "";
#endif
}

std::string reason(const std::error_code& ec) {
#ifdef _WIN32
    if (ec.category() == std::system_category()) {
        wchar_t wide[512];
        auto size = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, DWORD(ec.value()), 0, wide, DWORD(std::size(wide)), nullptr);
        while (size && (wide[size - 1] == L'\r' || wide[size - 1] == L'\n' || wide[size - 1] == L' ')) --size;
        std::string out(std::size_t(size) * 3, '\0');
        out.resize(size ? std::size_t(WideCharToMultiByte(CP_UTF8, 0, wide, int(size), out.data(), int(out.size()), nullptr, nullptr)) : 0);
        const auto number = "error " + std::to_string(ec.value());
        return out.empty() ? number : out + " (" + number + ")";
    }
#endif
    return ec.message();
}

Replacement::Replacement(fs::path folder, fs::path map)
    : folder_(std::move(folder)), map_(std::move(map)), work_(beside(folder_, "partial")), workMap_(beside(map_, "partial")),
      previous_(beside(folder_, "previous")), trash_(beside(folder_, "trash")) {}

Replacement::~Replacement() {
    std::error_code ec;
    for (const auto& path : {work_, workMap_, trash_}) fs::remove_all(path, ec);
}

Status Replacement::recover() const {
    std::error_code ec;
    fs::remove_all(trash_, ec);
    if (fs::exists(previous_, ec)) {  // It is always whole; what is being deleted has the other name.
        const bool lost = !fs::exists(folder_, ec);
        if (!move(previous_, lost ? folder_ : trash_, ec)) return failed(lost ? folder_ : previous_, ec);
        fs::remove_all(trash_, ec);
    }
    for (const auto& path : {work_, workMap_}) {
        fs::remove_all(path, ec);
        if (ec) return base::Error{base::ErrorCode::MissingInput, shown(path), "is left from an earlier build and cannot be removed: " + reason(ec)};
    }
    return {};
}

Status Replacement::commit() {
    std::error_code ec, ignored;
    const bool before = fs::exists(folder_, ec);
    // A folder moves as a whole or not at all, also when a program has one of its files open.
    if (before && !move(folder_, previous_, ec)) return failed(folder_, ec);
    const auto back = [&](const fs::path& path) {
        auto error = failed(path, ec);
        if (before && !move(previous_, folder_, ec))
            error.message += "; it is in " + shown(previous_) + " now, and the next build puts it back";
        return error;
    };
    if (!move(work_, folder_, ec)) return back(folder_);
    if (!move(workMap_, map_, ec)) {
        fs::rename(folder_, work_, ignored);
        return back(map_);
    }
    // Under this name it is never taken for a release that has to come back.
    if (before && move(previous_, trash_, ignored)) fs::remove_all(trash_, ignored);
    return {};
}
}
