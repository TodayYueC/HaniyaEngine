#pragma once
// Small files a game keeps for the person playing, outside the game's own folder.
#include <haniya/platform/Window.hpp>
#include <haniya/world/World.hpp>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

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

    // Written beside the old file first, so a crash leaves one or the other.
    world::Status saveControls(const std::string& json) const {
        const auto path = folder_ / "controls.json", next = folder_ / "controls.json.new";
        std::error_code ec;
        std::filesystem::create_directories(folder_, ec);
        if (ec) return failed(folder_, ec);
        errno = 0;
        {
            std::ofstream out(next, std::ios::binary);
            out << json;
            if (!out.flush()) return failed(next, {errno ? errno : EIO, std::generic_category()});
        }
        std::filesystem::rename(next, path, ec);
        if (ec) return failed(path, ec);
        return {};
    }

private:
    static base::Error failed(const std::filesystem::path& path, const std::error_code& why) {
        const auto name = path.u8string();
        // The system's own message can be in the language and code page of the user; this one is plain ASCII.
        return {base::ErrorCode::Unknown, std::string(name.begin(), name.end()), "cannot be written: " + why.default_error_condition().message()};
    }
    std::filesystem::path folder_;
};
}  // namespace haniya
