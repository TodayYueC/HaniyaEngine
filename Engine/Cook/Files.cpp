#include "Files.hpp"
#include <haniya/base/Paths.hpp>
#include <chrono>
#include <cstdlib>
#include <random>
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

WorkFolder::WorkFolder(const char* purpose)
    : path_(fs::temp_directory_path() / ("haniya-" + std::string(purpose) + "-" + std::to_string(std::random_device{}()) + std::to_string(std::random_device{}()))) {
    fs::create_directories(path_);
}
WorkFolder::~WorkFolder() {
    std::error_code ec;
    // Windows keeps a program that has just ended open for a moment.
    for (const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5); fs::remove_all(path_, ec) == std::uintmax_t(-1) && std::chrono::steady_clock::now() < until;)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

Replacement::Item::Item(fs::path at) : place(std::move(at)), work(beside(place, "partial")), previous(beside(place, "previous")) {}

Replacement::Replacement(fs::path folder, const std::vector<fs::path>& files) : trash_(beside(folder, "trash")) {
    items_.emplace_back(std::move(folder));
    for (const auto& file : files) if (!file.empty()) items_.emplace_back(file);
}

Replacement::~Replacement() {
    std::error_code ec;
    for (const auto& item : items_) fs::remove_all(item.work, ec);
    fs::remove_all(trash_, ec);
}

fs::path Replacement::work(const fs::path& file) const {
    for (const auto& item : items_) if (item.place == file) return item.work;
    return {};
}

Status Replacement::recover() const {
    std::error_code ec;
    fs::remove_all(trash_, ec);
    // The folder comes last: once it is there beside its predecessor, all of the next release is.
    const auto& folder = items_[0];
    const bool done = fs::exists(folder.previous, ec) && fs::exists(folder.place, ec);
    for (auto item = items_.rbegin(); item != items_.rend(); ++item) {
        if (!fs::exists(item->previous, ec)) continue;  // It is always whole; what is being deleted has the other name.
        const auto& to = done ? trash_ : item->place;
        if (!move(item->previous, to, ec)) return failed(done ? item->previous : to, ec);
        fs::remove_all(trash_, ec);
    }
    for (const auto& item : items_) {
        fs::remove_all(item.work, ec);
        if (ec) return base::Error{base::ErrorCode::MissingInput, shown(item.work), "is left from an earlier build and cannot be removed: " + reason(ec)};
    }
    return {};
}

Status Replacement::commit() {
    std::error_code ec, ignored;
    std::vector<const Item*> placed, saved;
    const auto back = [&](const fs::path& path) {
        auto error = failed(path, ec);
        for (const auto* item : placed) fs::rename(item->place, item->work, ignored);
        for (const auto* item : saved)
            if (!move(item->previous, item->place, ignored)) error.message += "; " + shown(item->place) + " is in " + shown(item->previous) + " now, and the next build puts it back";
        return error;
    };
    for (auto item = items_.rbegin(); item != items_.rend(); ++item) {
        if (&*item != &items_[0] && fs::is_directory(item->place, ec)) {
            ec = std::make_error_code(std::errc::is_a_directory);
            return back(item->place);
        }
        // A folder moves as a whole or not at all, also when a program has one of its files open.
        if (fs::exists(item->place, ec)) {
            if (!move(item->place, item->previous, ec)) return back(item->place);
            saved.push_back(&*item);
        }
        if (!move(item->work, item->place, ec)) return back(item->place);
        placed.push_back(&*item);
    }
    // Under this name it is never taken for a release that has to come back. The folder is the last here too.
    for (const auto* item : saved) if (move(item->previous, trash_, ignored)) fs::remove_all(trash_, ignored);
    return {};
}
}
