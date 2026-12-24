#pragma once
// Files that change while the preview runs, and the TypeScript build they start.
#include <haniya/cook/TypeScript.hpp>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace haniya {
class FileWatch {
public:
    // Everything below the folder whose name ends with one of these.
    FileWatch(std::filesystem::path folder, std::vector<std::string> endings);
    // Files that appeared, vanished or were written since the last answer, once they have been still for a call.
    std::vector<std::filesystem::path> changed();

private:
    struct Stamp {
        std::filesystem::file_time_type time;
        std::uintmax_t size;
        bool operator==(const Stamp&) const = default;
    };
    using Files = std::map<std::filesystem::path, Stamp>;
    Files look() const;

    std::filesystem::path folder_;
    std::vector<std::string> endings_;
    Files known_, seen_;
};

// Makes dist/ beside the game. New scripts are there before their types are checked, which takes longer.
class ScriptBuild {
public:
    ScriptBuild(std::filesystem::path project, std::filesystem::path tools) : project_(std::move(project)), tools_(std::move(tools)) {}
    ~ScriptBuild() { stop(); }
    ScriptBuild(const ScriptBuild&) = delete;
    ScriptBuild& operator=(const ScriptBuild&) = delete;

    struct Result {
        enum class Stage { Written, Checked } stage;  // Written: dist/ is new, or stays as it was after a failure.
        bool good;
        std::string text;  // What went wrong, with places as "src/main.ts:12:5".
    };
    std::string declarations;  // Of the engine and the project's extensions.
    void start();              // A running build is stopped: its files are out of date.
    bool running() const { return thread_.joinable(); }
    std::optional<Result> poll();

private:
    void stop();

    std::filesystem::path project_, tools_;
    std::thread thread_;
    std::atomic<bool> stop_ = false;
    std::mutex mutex_;  // Of what follows.
    std::vector<Result> results_;
    bool ended_ = false;
};
}  // namespace haniya
