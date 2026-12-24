#pragma once
// Loading files of one kind from memory, for the tests of the formats.
#include <haniya/import/Import.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace memoryfiles {
using namespace haniya;
using assets::Kind;
using base::ErrorCode;

inline void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
inline const assets::Importers table = importers::standard();

struct Loaded {
    std::optional<content::Value> value;
    base::Error error{};
    std::vector<content::Loss> losses;
};
inline Loaded load(const std::string& path, std::string_view bytes, Kind kind, const importers::Settings& settings = {}) {
    Loaded out;
    const auto none = [](std::string_view name) -> base::Result<std::string_view> {
        return base::Error{ErrorCode::MissingInput, std::string(name), "no such file"};
    };
    auto result = importers::load(table, {path, bytes, none, &table}, kind, settings, out.losses);
    if (auto* error = std::get_if<base::Error>(&result)) out.error = *error;
    else out.value = std::get<content::Value>(std::move(result));
    return out;
}
template<class T> T good(const std::string& path, std::string_view bytes, Kind kind, const importers::Settings& settings = {}) {
    auto out = load(path, bytes, kind, settings);
    check(out.value.has_value(), path + ": " + out.error.path + ": " + out.error.message);
    return std::get<T>(std::move(*out.value));
}
inline void bad(const std::string& path, std::string_view bytes, Kind kind, ErrorCode code, const std::string& says = {}) {
    const auto out = load(path, bytes, kind);
    check(!out.value, path + " should not load");
    check(out.error.code == code, path + ": unexpected " + std::string(base::codeName(out.error.code)) + ": " + out.error.message);
    check(out.error.path.starts_with(path), path + " is not named in " + out.error.path);
    check(out.error.message.find(says) != std::string::npos, path + ": \"" + out.error.message + "\" lacks \"" + says + "\"");
}
inline std::string read(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    check(bool(in), "cannot read " + file.string());
    return {std::istreambuf_iterator<char>(in), {}};
}
}
using namespace memoryfiles;
