#pragma once
// What reading project.haniya and package.haniya have in common.
#include <haniya/base/Paths.hpp>
#include <haniya/runtime/Project.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <sstream>

namespace haniya::runtime {
inline Result<std::string> readTextFile(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return Error{ErrorCode::MissingInput, base::pathText(file), "cannot open file"};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

inline Result<std::string> requireRelPath(const nlohmann::json& obj, const char* key, const std::string& fallback, bool required) {
    if (!obj.contains(key)) {
        if (required) return Error{ErrorCode::MissingInput, key, std::string("missing required field: ") + key};
        return fallback;
    }
    if (!obj.at(key).is_string()) return Error{ErrorCode::InvalidValue, key, "expected relative path string"};
    const std::string val = obj.at(key).get<std::string>();
    if (!isCleanRelativePath(val))
        return Error{ErrorCode::OutsideRoot, key, "path must be a clean root-relative POSIX path"};
    return val;
}

// A name nobody reads would look as if it had been understood.
inline std::optional<Error> onlyKnown(const nlohmann::json& object, const std::string& at, std::initializer_list<std::string_view> names) {
    for (const auto& [key, value] : object.items()) {
        if (std::ranges::find(names, key) != names.end()) continue;
        std::string known;
        for (const auto name : names) (known += known.empty() ? "" : ", ") += name;
        return Error{ErrorCode::InvalidValue, at + key, "unknown setting; use " + known};
    }
    return std::nullopt;
}
}  // namespace haniya::runtime
