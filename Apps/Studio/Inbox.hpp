#pragma once
#include "Session.hpp"
#include <map>

namespace haniya::studio {
// Mailbox protocol for external tools. No model SDK or network connection.
class Inbox {
public:
    explicit Inbox(const std::filesystem::path& scene);
    std::filesystem::path newTask() const;
    nlohmann::json list() const;
    // Called at a low frequency, never in the player. Wait for two matching
    // observations so partial editor saves cannot replace a live document.
    nlohmann::json poll(Session& session);
    void trackAssets(const Scene& scene);
    void decide(bool kept);
    const std::filesystem::path& pending() const { return pending_; }
private:
    struct Stamp {
        std::filesystem::file_time_type time;
        std::uintmax_t bytes;
        bool operator==(const Stamp&) const = default;
    };
    struct File {
        std::optional<Stamp> last, handled;
        bool ready(const std::filesystem::path& file);
    };
    std::filesystem::path scene_, root_, pending_;
    std::map<std::filesystem::path,File> files_;
    std::map<std::string,File> visuals_;
};
}
