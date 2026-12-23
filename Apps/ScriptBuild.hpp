#pragma once
// Files that change while the preview runs, and the TypeScript build they start.
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

struct SDL_Process;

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

// Runs Tools/BuildTs.py beside the game. dist/ stays as it is when it fails.
class ScriptBuild {
public:
    // Looks for the tool in `from` and the folders above it.
    ScriptBuild(const std::filesystem::path& from, std::filesystem::path project, std::filesystem::path declarations);
    ~ScriptBuild();
    ScriptBuild(const ScriptBuild&) = delete;
    ScriptBuild& operator=(const ScriptBuild&) = delete;

    struct Result {
        bool good;
        std::string text;  // What went wrong, with places as "src/main.ts:12:5".
    };
    void start();  // A running build is stopped: its files are out of date.
    bool running() const { return process_; }
    std::optional<Result> poll();

private:
    void stop();

    std::filesystem::path tool_, project_, declarations_;
    SDL_Process* process_ = nullptr;
    std::string output_, failure_;
};
}  // namespace haniya
