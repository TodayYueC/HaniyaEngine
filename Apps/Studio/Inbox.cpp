#include "Inbox.hpp"
#include "Engine/Document.hpp"
#include "Engine/AssetPath.hpp"
#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace haniya::studio {
namespace fs = std::filesystem;
using Json = nlohmann::json;

Inbox::Inbox(const fs::path& scene) : scene_(fs::absolute(scene).lexically_normal()),
    root_(scene_.parent_path()/".haniya"/"feedback"/scene_.filename()) {}

fs::path Inbox::newTask() const {
    using namespace std::chrono;
    return root_/std::to_string(duration_cast<microseconds>(system_clock::now().time_since_epoch()).count());
}

Json Inbox::list() const {
    Json tasks = Json::array();
    if (!fs::is_directory(root_)) return tasks;
    auto utf8 = [](const fs::path& path) {
        auto bytes = path.generic_u8string();
        return std::string(bytes.begin(),bytes.end());
    };
    for (const auto& entry : fs::directory_iterator(root_)) {
        const auto& task = entry.path();
        if (entry.is_symlink() || !entry.is_directory() || task.filename().native().front()=='.') continue;
        const auto file = task/"request.json";
        if (!fs::is_regular_file(file)) continue;
        Json item = {{"request",utf8(file)}, {"reply",utf8(task/"proposal.json")}};
        try {
            const auto doc = readDocument(file);
            item["text"] = doc.at("text");
            item["revision"] = doc.at("revision");
            item["status"] = fs::exists(task/"proposal.json") ? "replied" : "waiting";
            if (fs::exists(task/"decision.json")) item["status"] = readDocument(task/"decision.json").at("status");
        } catch (const std::exception& e) {
            item["status"] = "invalid";
            item["error"] = e.what();
        }
        tasks.push_back(std::move(item));
    }
    std::sort(tasks.begin(),tasks.end(),[](const Json& a,const Json& b){return a.at("request")>b.at("request");});
    return tasks;
}

bool Inbox::File::ready(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file,ec)) { last.reset(); return false; }
    const auto time = fs::last_write_time(file,ec);
    if (ec) return false;
    const auto bytes = fs::file_size(file,ec);
    if (ec) return false;
    const Stamp stamp{time,bytes};
    if (last != stamp) { last = stamp; return false; }
    if (handled == stamp) return false;
    handled = stamp;
    return true;
}

void Inbox::trackAssets(const Scene& scene) {
    visuals_.clear();
    for (const auto& entity : scene.entities) {
        for (const auto* path : {&entity.model,&entity.texture}) {
            if (path->empty() || visuals_.contains(*path)) continue;
            auto& entry = visuals_[*path];
            entry.ready(scene_.parent_path()/assetPath(*path));
            entry.handled = entry.last;
        }
    }
}

Json Inbox::poll(Session& session) {
    if (!pending_.empty()) return {};
    auto& disk = files_[scene_];
    if (disk.ready(scene_)) {
        auto report = session.receiveDisk(load(scene_));
        if (!report.empty()) return report;
    }
    if (!disk.last || disk.last != disk.handled) return {};
    auto changes = Json::array();
    for (auto& [path,entry] : visuals_) {
        if (entry.ready(scene_.parent_path()/assetPath(path)))
            changes.push_back({{"id",nullptr},{"field","asset"},{"from","Cached"},{"to",path}});
    }
    if (!changes.empty()) {
        if (session.prepareAssets) session.prepareAssets(session.scene());
        return {{"external",true},{"assetsOnly",true},{"changes",std::move(changes)}};
    }
    if (!fs::is_directory(root_)) return {};
    std::vector<fs::path> tasks;
    for (const auto& item : fs::directory_iterator(root_)) {
        if (item.is_symlink() || !item.is_directory() || item.path().filename().native().front()=='.') continue;
        const auto& task = item.path();
        if (!fs::exists(task/"request.json") || fs::exists(task/"decision.json")) continue;
        const auto reply = task/"proposal.json";
        if (fs::is_regular_file(reply) && !fs::is_symlink(reply)) tasks.push_back(task);
    }
    std::sort(tasks.begin(),tasks.end());
    for (const auto& task : tasks) {
        const auto reply = task/"proposal.json";
        if (!files_[reply].ready(reply)) continue;
        // Compare contents too: external editors do not necessarily increment revision.
        if (!session.isDiskSnapshot(parseScene(readDocument(scene_)))) {
            disk.handled.reset();
            files_[reply].handled.reset();
            return {};
        }
        const auto base = parseScene(readDocument(task/"before.scene.json"));
        auto result = session.rehearse(readDocument(reply),&base);
        if (result.at("changes").empty()) continue;
        pending_ = task;
        result["task"] = task.filename().string();
        return result;
    }
    return {};
}

void Inbox::decide(bool kept) {
    if (pending_.empty()) return;
    const auto task = std::exchange(pending_,fs::path{});
    createDocument(task/"decision.json",{{"status",kept?"kept-in-editor":"rejected"},
                                          {"savedByDecision",false}});
}
}
