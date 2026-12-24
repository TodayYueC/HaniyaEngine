#pragma once
// Recordings of games as files, and what playing them again showed, as JSON.
#include <haniya/base/Paths.hpp>
#include <haniya/world/Replay.hpp>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>

namespace haniya::recordings {
inline std::shared_ptr<const world::Recording> load(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + base::pathText(path));
    auto decoded = world::decode(std::string(std::istreambuf_iterator<char>(in), {}));
    if (const auto* error = std::get_if<base::Error>(&decoded)) throw std::runtime_error(base::pathText(path) + ": " + error->path + ": " + error->message);
    return std::make_shared<const world::Recording>(std::get<0>(std::move(decoded)));
}

inline std::size_t save(const std::filesystem::path& path, const world::Recording& recording) {
    const auto text = world::encode(recording);
    std::ofstream out(path, std::ios::binary);
    if (!(out << text) || !out.flush()) throw std::runtime_error("cannot write " + base::pathText(path));
    return text.size();
}

inline nlohmann::json report(const world::ReplayReport& rep) {
    using Json = nlohmann::json;
    Json out = {{"matches", rep.matches()}, {"rebound", rep.rebound()}, {"compared", rep.compared}};
    if (rep.divergedAt) {
        out["divergedAt"] = rep.divergedAt->value;
        for (const auto& p : rep.parts) out["parts"].push_back(p.name);
    }
    if (rep.error) out["error"] = {{"path", rep.error->path}, {"message", rep.error->message}};
    for (const auto& m : rep.mismatches) out["mismatches"].push_back({{"what", m.what}, {"name", m.name}});
    return out;
}
}  // namespace haniya::recordings
