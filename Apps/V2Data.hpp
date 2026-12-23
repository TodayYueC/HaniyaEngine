#pragma once
// Small files a game keeps for the person playing, outside the game's own folder.
#include <haniya/platform/Window.hpp>
#include <haniya/base/Paths.hpp>
#include <haniya/runtime/UserFiles.hpp>
#include <haniya/world/World.hpp>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace haniya {
class V2Data {
public:
    explicit V2Data(std::filesystem::path folder) : folder_(std::move(folder)) {}

    static base::Result<V2Data> forProject(const std::string& id) {
        auto folder = platform::dataFolder("HaniyaEngine", id);
        if (auto* error = std::get_if<base::Error>(&folder)) return *error;
        const auto& utf8 = std::get<std::string>(folder);
        return V2Data(std::filesystem::path(reinterpret_cast<const char8_t*>(utf8.c_str())));
    }

    std::string controls() const {
        std::ifstream in(folder_ / "controls.json", std::ios::binary);  // Missing until something is changed.
        std::ostringstream text;
        if (in) text << in.rdbuf();
        return text.str();
    }

    std::filesystem::path files() const { return folder_ / "files"; }  // Of ctx.files.

    world::Status saveControls(const std::string& json) const {
        const auto path = folder_ / "controls.json";
        const auto failed = runtime::replaceFile(path, {reinterpret_cast<const std::uint8_t*>(json.data()), json.size()});
        if (!failed) return {};
        return base::Error{base::ErrorCode::Unknown, base::pathText(path), "cannot be written: " + failed->message};
    }

private:
    std::filesystem::path folder_;
};
}  // namespace haniya
