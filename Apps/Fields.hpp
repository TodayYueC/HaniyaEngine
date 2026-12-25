#pragma once
// The fields of a request. A name that nobody reads would look as if it had been understood.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace haniya {
inline void onlyFields(const nlohmann::json& object, std::string_view what, const std::vector<std::string_view>& names) {
    if (!object.is_object()) throw std::invalid_argument(std::string(what) + " must be an object");
    for (const auto& [key, value] : object.items()) {
        if (std::ranges::find(names, key) != names.end()) continue;
        std::string all;
        for (const auto name : names) all += (all.empty() ? "" : ", ") + std::string(name);
        throw std::invalid_argument(std::string(what) + ": there is no field " + key + "; " + (all.empty() ? "it has none" : "fields are " + all));
    }
}
}  // namespace haniya
