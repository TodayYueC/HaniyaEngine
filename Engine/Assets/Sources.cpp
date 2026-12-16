#include <haniya/assets/Sources.hpp>
#include <algorithm>
#include <fstream>
#include <system_error>

namespace haniya::assets {
namespace fs = std::filesystem;
namespace {
fs::path native(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

std::string text(const fs::path& path) {
    const auto bytes = path.generic_u8string();
    return {bytes.begin(), bytes.end()};
}

bool sameIgnoringCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
        if (lower(a[i]) != lower(b[i])) return false;
    }
    return true;
}

Error invalid(std::string message) { return {ErrorCode::InvalidValue, {}, std::move(message)}; }
}

Result<std::string> resolve(std::string_view from, std::string_view reference) {
    if (reference.empty()) return invalid("empty path");
    if (reference.front() == '/') return Error{ErrorCode::OutsideRoot, {}, "absolute path " + std::string(reference)};
    for (const char c : reference) {
        if (c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20)
            return invalid("unportable character in " + std::string(reference));
    }
    std::vector<std::string_view> parts;
    auto split = [](std::string_view path, auto&& each) {
        std::size_t start = 0;
        for (;;) {
            const auto end = path.find('/', start);
            each(path.substr(start, end == path.npos ? path.npos : end - start));
            if (end == path.npos) return;
            start = end + 1;
        }
    };
    if (const auto slash = from.rfind('/'); slash != from.npos)
        split(from.substr(0, slash), [&](std::string_view part) { parts.push_back(part); });
    std::optional<Error> error;
    split(reference, [&](std::string_view part) {
        if (error) return;
        if (part.empty()) error = invalid("empty component in " + std::string(reference));
        else if (part == ".") return;
        else if (part == "..") {
            if (parts.empty()) error = Error{ErrorCode::OutsideRoot, {}, std::string(reference) + " leaves the root"};
            else parts.pop_back();
        } else if (part.back() == ' ' || part.back() == '.') {
            error = invalid("component ending in space or dot in " + std::string(reference));
        } else {
            parts.push_back(part);
        }
    });
    if (error) return *error;
    if (parts.empty()) return invalid(std::string(reference) + " names the root");
    std::string result;
    for (const auto part : parts) {
        if (!result.empty()) result += '/';
        result += part;
    }
    return result;
}

Result<SourceRoot> SourceRoot::open(const fs::path& root, std::uint64_t limit) {
    std::error_code ec;
    auto canonical = fs::canonical(root, ec);
    if (ec || !fs::is_directory(canonical, ec))
        return Error{ErrorCode::MissingInput, text(root), "source root is not a directory"};
    return SourceRoot(std::move(canonical), limit);
}

const std::vector<std::string>& SourceRoot::listing(const fs::path& directory) {
    auto [it, inserted] = listings_.try_emplace(directory);
    if (inserted) {
        std::error_code ec;
        for (fs::directory_iterator entry(directory, ec), end; !ec && entry != end; entry.increment(ec))
            it->second.push_back(text(entry->path().filename()));
        std::sort(it->second.begin(), it->second.end());
    }
    return it->second;
}

Result<fs::path> SourceRoot::locate(std::string_view path) {
    probes_.emplace(path);
    auto normal = resolve({}, path);
    if (auto* error = std::get_if<Error>(&normal)) return Error{error->code, std::string(path), error->message};
    if (std::get<std::string>(normal) != path) return Error{ErrorCode::InvalidValue, std::string(path), "path is not normalized"};
    fs::path current = root_;
    std::string walked;
    std::size_t start = 0;
    for (;;) {
        const auto end = path.find('/', start);
        const auto part = path.substr(start, end == path.npos ? path.npos : end - start);
        if (!walked.empty()) walked += '/';
        const auto& names = listing(current);
        if (!std::binary_search(names.begin(), names.end(), part)) {
            const auto other = std::find_if(names.begin(), names.end(), [&](const std::string& name) {
                return sameIgnoringCase(name, part);
            });
            if (other != names.end())
                return Error{ErrorCode::CaseConflict, std::string(path), "differs in case from " + walked + *other};
            return Error{ErrorCode::MissingInput, std::string(path), "missing input"};
        }
        walked += part;
        current /= native(part);
        std::error_code ec;
        if (fs::is_symlink(current, ec)) return Error{ErrorCode::OutsideRoot, std::string(path), "link " + walked + " is not followed"};
        if (end == path.npos) break;
        start = end + 1;
    }
    std::error_code ec;
    if (!fs::is_regular_file(current, ec)) return Error{ErrorCode::MissingInput, std::string(path), "not a regular file"};
    // Junctions and other reparse points are not links to is_symlink on every platform.
    if (fs::canonical(current, ec) != current || ec)
        return Error{ErrorCode::OutsideRoot, std::string(path), "resolves outside its spelled location"};
    return current;
}

Result<std::uint64_t> SourceRoot::size(std::string_view path) {
    auto file = locate(path);
    if (auto* error = std::get_if<Error>(&file)) return *error;
    std::error_code ec;
    const auto bytes = fs::file_size(std::get<fs::path>(file), ec);
    if (ec) return Error{ErrorCode::MissingInput, std::string(path), "cannot read size"};
    return std::uint64_t(bytes);
}

Result<std::string> SourceRoot::read(std::string_view path, std::uint64_t bytes) {
    auto file = locate(path);
    if (auto* error = std::get_if<Error>(&file)) return *error;
    std::error_code ec;
    const std::uint64_t total = fs::file_size(std::get<fs::path>(file), ec);
    if (ec) return Error{ErrorCode::MissingInput, std::string(path), "cannot read size"};
    const auto wanted = std::min(total, bytes);
    if (wanted > limit_)
        return Error{ErrorCode::OutOfRange, std::string(path), std::to_string(total) + " bytes exceed the read limit of " + std::to_string(limit_)};
    std::ifstream in(std::get<fs::path>(file), std::ios::binary);
    std::string data(static_cast<std::size_t>(wanted), '\0');
    if (!in.read(data.data(), static_cast<std::streamsize>(data.size())))
        return Error{ErrorCode::MissingInput, std::string(path), "read failed"};
    reads_.emplace(path);
    return data;
}

bool SourceRoot::exists(std::string_view path) {
    return std::holds_alternative<fs::path>(locate(path));
}
}
