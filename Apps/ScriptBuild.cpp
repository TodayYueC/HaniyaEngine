#include "ScriptBuild.hpp"
#include <haniya/base/Paths.hpp>
#include <algorithm>
#include <utility>

namespace haniya {
namespace fs = std::filesystem;

FileWatch::FileWatch(fs::path folder, std::vector<std::string> endings) : folder_(std::move(folder)), endings_(std::move(endings)) {
    known_ = seen_ = look();
}

FileWatch::Files FileWatch::look() const {
    Files files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder_, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const auto name = base::pathText(it->path().filename());
        if (std::none_of(endings_.begin(), endings_.end(), [&](const std::string& ending) { return name.ends_with(ending); })) continue;
        std::error_code gone;  // An editor may be replacing it right now.
        const Stamp stamp{it->last_write_time(gone), it->file_size(gone)};
        if (!gone) files.emplace(it->path(), stamp);
    }
    return files;
}

std::vector<fs::path> FileWatch::changed() {
    auto now = look();
    std::vector<fs::path> out;
    if (now == seen_ && now != known_) {
        for (const auto& [path, stamp] : now)
            if (const auto it = known_.find(path); it == known_.end() || it->second != stamp) out.push_back(path);
        for (const auto& [path, stamp] : known_)
            if (!now.contains(path)) out.push_back(path);
        known_ = now;
    }
    seen_ = std::move(now);
    return out;
}

void ScriptBuild::stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    stop_ = false;
    results_.clear();
    ended_ = false;
}

void ScriptBuild::start() {
    stop();
    thread_ = std::thread([this, said = declarations] {
        bool written = false;
        const auto say = [this](Result result) {
            const std::lock_guard held(mutex_);
            results_.push_back(std::move(result));
        };
        cook::ScriptJob job{tools_, said};
        job.stop = &stop_;
        job.written = [&] {
            written = true;
            say({Result::Stage::Written, true, {}});
        };
        const auto made = cook::makeScripts(project_, job);
        const auto stage = written ? Result::Stage::Checked : Result::Stage::Written;
        if (const auto* error = std::get_if<base::Error>(&made)) say({stage, false, (error->path.empty() ? "" : error->path + ": ") + error->message});
        else say({stage, true, {}});
        const std::lock_guard held(mutex_);
        ended_ = true;
    });
}

std::optional<ScriptBuild::Result> ScriptBuild::poll() {
    if (!thread_.joinable()) return {};
    const std::lock_guard held(mutex_);
    if (results_.empty()) return {};
    auto first = std::move(results_.front());
    results_.erase(results_.begin());
    if (results_.empty() && ended_) thread_.join();
    return first;
}
}  // namespace haniya
