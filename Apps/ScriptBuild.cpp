#include "ScriptBuild.hpp"
#include "ToolFolder.hpp"
#include <haniya/base/Paths.hpp>
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <regex>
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

ScriptBuild::ScriptBuild(const fs::path& from, fs::path project, fs::path folder)
    : project_(std::move(project)), folder_(std::move(folder)) {
    if (const auto tools = toolFolder(from); !tools.empty()) tool_ = tools / "BuildTs.py";
}

ScriptBuild::~ScriptBuild() { stop(); }

void ScriptBuild::stop() {
    if (!process_) return;
    SDL_KillProcess(process_, true);
    SDL_WaitProcess(process_, true, nullptr);
    SDL_DestroyProcess(process_);
    process_ = nullptr;
}

void ScriptBuild::start() {
    stop();
    output_.clear();
    failure_.clear();
    written_ = false;
    if (tool_.empty()) {
        failure_ = "TypeScript is not built: Tools/BuildTs.py is in no folder above the haniya program";
        return;
    }
#ifdef _WIN32
    const char* python = "python";
#else
    const char* python = "python3";
#endif
    const auto utf8 = [](const fs::path& path) { const auto text = path.u8string(); return std::string(text.begin(), text.end()); };
    const std::array<std::string, 6> args{utf8(tool_), utf8(project_), "--dts", utf8(folder_ / "engine.d.ts"), "--live", utf8(folder_ / "scripts")};
    const char* line[] = {python, "-X", "utf8", args[0].c_str(), args[1].c_str(), args[2].c_str(), args[3].c_str(), args[4].c_str(), args[5].c_str(), nullptr};
    const auto properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, static_cast<void*>(line));
    SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    process_ = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    if (!process_) failure_ = std::string("TypeScript is not built: ") + python + " does not start: " + SDL_GetError();
}

std::optional<ScriptBuild::Result> ScriptBuild::poll() {
    using Stage = Result::Stage;
    if (!failure_.empty()) return Result{Stage::Written, false, std::exchange(failure_, {})};
    if (!process_) return {};
    const auto drain = [&] {
        char block[4096];
        while (const auto size = SDL_ReadIO(SDL_GetProcessOutput(process_), block, sizeof block)) output_.append(block, size);
    };
    drain();
    std::erase(output_, '\r');
    if (constexpr std::string_view mark = "BuildTs: transpiled\n"; !written_ && output_.starts_with(mark)) {
        output_.erase(0, mark.size());
        written_ = true;
        return Result{Stage::Written, true, {}};
    }
    int code = 0;
    if (!SDL_WaitProcess(process_, false, &code)) return {};
    drain();
    SDL_DestroyProcess(process_);
    process_ = nullptr;
    const auto stage = written_ ? Stage::Checked : Stage::Written;
    if (!code) return Result{stage, true, {}};
    // tsc writes "../../game/src/main.ts(12,5): error TS1: ..."; the place reads like everywhere else in the engine.
    std::string text;
    std::erase(output_, '\r');
    static const std::regex place(R"(^\S*?(src/\S+\.ts)\((\d+),(\d+)\): (?:error:? )?)");
    for (std::size_t at = 0; at < output_.size();) {
        const auto end = std::min(output_.find('\n', at), output_.size());
        auto line = output_.substr(at, end - at);
        at = end + 1;
        if (line.starts_with("FAIL: ")) line = line.ends_with(':') ? "" : line.substr(6);  // What follows says it all.
        if (line.empty()) continue;
        text += (text.empty() ? "" : "\n") + std::regex_replace(line, place, "$1:$2:$3: ");
    }
    return Result{stage, false, std::move(text)};
}
}  // namespace haniya
